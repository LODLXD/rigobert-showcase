// Reads the current version and its notes for the release workflow.
//
// Sources of truth: FIRMWARE_VERSION in the firmware, the same constant in
// the web UI mock server (both must match) and the hand-maintained
// VERSION_HISTORY in the web UI. The script aborts if anything does not
// match, so a half-finished release is never created.
//
// Inputs (environment variables):
//   FIRMWARE     path to main/main.c
//   MOCK_SERVER  path to docker/webui-preview/mock_server.py
//   CHANGELOG    path to main/webpage/script.js (contains VERSION_HISTORY)
// Outputs:
//   version=<x.y.z> in $GITHUB_OUTPUT, the notes in release-notes.md

import { appendFileSync, readFileSync, writeFileSync } from 'node:fs';

// GitHub Actions treats log lines starting with "::" as commands
// (::add-mask::, ::warning:: ...). Therefore:
// 1. Changelog content only goes to release-notes.md, never to the log.
// 2. Error messages are escaped as documented by GitHub, so a line break
//    in a value cannot create a command line of its own.
function escapeCommandData(text) {
  return String(text).replaceAll('%', '%25').replaceAll('\r', '%0D').replaceAll('\n', '%0A');
}

function fail(message) {
  console.error(`::error::${escapeCommandData(message)}`);
  process.exit(1);
}

function readVersion(envName, pattern) {
  const path = process.env[envName];
  if (!path) fail(`${envName} is not set.`);
  const match = readFileSync(path, 'utf8').match(pattern);
  if (!match) fail(`No version found in ${path}.`);
  return match[1];
}

const firmware = readVersion('FIRMWARE', /^#define\s+FIRMWARE_VERSION\s+"([^"]+)"/m);
const mock = readVersion('MOCK_SERVER', /^FIRMWARE_VERSION\s*=\s*"([^"]+)"/m);
if (firmware !== mock) fail(`Versions do not match: firmware=${firmware}, mock server=${mock}`);
// Plain SemVer only, so nothing unexpected ends up in tag names or commands.
if (!/^\d+\.\d+\.\d+$/.test(firmware)) fail(`Invalid version: ${firmware}`);
const version = firmware;

const changelogPath = process.env.CHANGELOG;
if (!changelogPath) fail('CHANGELOG is not set.');
const source = readFileSync(changelogPath, 'utf8');
const block = source.match(/const VERSION_HISTORY = \[([\s\S]*?)\n\];/);
if (!block) fail(`VERSION_HISTORY not found in ${changelogPath}.`);

// Each entry is one line: { version: 'x.y.z', note: '...' },
const entries = [...block[1].matchAll(/\{\s*version:\s*'([^']+)',\s*note:\s*'((?:[^'\\]|\\.)*)'\s*\}/g)]
  .map((m) => ({ version: m[1], note: m[2].replace(/\\(.)/g, '$1') }));
const entry = entries.find((e) => e.version === version);
if (!entry) fail(`VERSION_HISTORY in ${changelogPath} has no entry for ${version}.`);
if (!entry.note.trim()) fail(`The entry for ${version} is empty.`);

const notes = [
  '## Was ist neu',
  '',
  `- ${entry.note.replace(/\s*\r?\n\s*/g, ' ')}`,
  '',
].join('\n');

writeFileSync('release-notes.md', notes);
if (process.env.GITHUB_OUTPUT) appendFileSync(process.env.GITHUB_OUTPUT, `version=${version}\n`);
// Only checked values go to the log: the version (plain SemVer).
console.log(`Version ${version}, notes written to release-notes.md`);
