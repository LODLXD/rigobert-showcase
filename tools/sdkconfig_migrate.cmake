# Einmalige, automatische Umstellung einer vorhandenen lokalen sdkconfig auf die
# eigene Partitionstabelle (partitions.csv, ab Firmware 2.0.0).
#
# Warum automatisch: sdkconfig.defaults wirkt nur auf eine NEU erzeugte
# sdkconfig. Die vorhandene enthaelt aber die WLAN-Zugangsdaten und soll nicht
# geloescht werden muessen. Deshalb werden hier genau die Zeilen der
# Partitionstabelle ersetzt - alles andere (WLAN, Token, ...) bleibt unberuehrt.
# Laeuft bei jedem CMake-Lauf, aendert aber nur etwas, wenn noch die alte
# Tabelle eingestellt ist.

if(DEFINED SDKCONFIG)
    get_filename_component(_rigobert_sdkconfig "${SDKCONFIG}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}/..")
else()
    set(_rigobert_sdkconfig "${CMAKE_CURRENT_LIST_DIR}/../sdkconfig")
endif()

if(EXISTS "${_rigobert_sdkconfig}")
    file(READ "${_rigobert_sdkconfig}" _rigobert_content)
    if(NOT _rigobert_content MATCHES "\nCONFIG_PARTITION_TABLE_CUSTOM=y")
        set(_rigobert_new "${_rigobert_content}")
        foreach(_opt SINGLE_APP SINGLE_APP_LARGE TWO_OTA TWO_OTA_LARGE TWO_OTA_ENCRYPTED_NVS CUSTOM)
            string(REGEX REPLACE "\n(# )?CONFIG_PARTITION_TABLE_${_opt}(=y| is not set)\n"
                   "\n# CONFIG_PARTITION_TABLE_${_opt} is not set\n" _rigobert_new "${_rigobert_new}")
        endforeach()
        string(REPLACE "\n# CONFIG_PARTITION_TABLE_CUSTOM is not set\n"
               "\nCONFIG_PARTITION_TABLE_CUSTOM=y\n" _rigobert_new "${_rigobert_new}")
        if(NOT _rigobert_new MATCHES "\nCONFIG_PARTITION_TABLE_CUSTOM=y")
            string(APPEND _rigobert_new "\nCONFIG_PARTITION_TABLE_CUSTOM=y\n")
        endif()
        string(REGEX REPLACE "\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"[^\"]*\""
               "\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.csv\"" _rigobert_new "${_rigobert_new}")
        string(REGEX REPLACE "\nCONFIG_PARTITION_TABLE_FILENAME=\"[^\"]*\""
               "\nCONFIG_PARTITION_TABLE_FILENAME=\"partitions.csv\"" _rigobert_new "${_rigobert_new}")
        if(NOT _rigobert_new MATCHES "\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=")
            string(APPEND _rigobert_new "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.csv\"\n")
        endif()

        file(WRITE "${_rigobert_sdkconfig}.vor-2.0" "${_rigobert_content}")
        file(WRITE "${_rigobert_sdkconfig}" "${_rigobert_new}")
        message(STATUS "Rigobert 2.0: sdkconfig auf die neue Partitionstabelle (partitions.csv) umgestellt. "
                       "WLAN-Zugangsdaten bleiben erhalten. Sicherung: sdkconfig.vor-2.0")
    endif()
endif()
