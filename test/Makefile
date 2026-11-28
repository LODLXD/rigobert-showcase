# Host-Tests fuer die reine Logik (ohne ESP32/ESP-IDF).
#   make -C test          alle Tests bauen und ausfuehren
#   make -C test clean

CC     ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O1 -g
CFLAGS += -I../main -D_DEFAULT_SOURCE -D_GNU_SOURCE
LDLIBS  = -lm

MAIN = ../main
TESTS = test_sun test_control test_settings test_motion test_debounce test_rlog test_led_pattern

.PHONY: all test clean
all test: $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; done
	@echo "Alle Host-Tests bestanden."

test_sun: test_sun.c $(MAIN)/sun.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

test_control: test_control.c $(MAIN)/control_logic.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

test_settings: test_settings.c $(MAIN)/settings.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

test_motion: test_motion.c $(MAIN)/motion_profile.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

test_debounce: test_debounce.c $(MAIN)/debounce.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

test_rlog: test_rlog.c $(MAIN)/rlog_core.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

test_led_pattern: test_led_pattern.c $(MAIN)/led_pattern.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

clean:
	rm -f $(TESTS)
	rm -rf *.dSYM
