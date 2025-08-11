#!/bin/sh /etc/rc.common

. /usr/lib/amx/scripts/amx_procd_init_functions.sh

START=START_ORDER
STOP=STOP_ORDER
USE_PROCD=1

name="pcm-manager"
PROG="/usr/bin/pcm-manager"
datamodel_root="PersistentConfiguration"
PROG_OPTIONS=""

#Show PCM backup files content
pcm_content(){
   for file in /cfg/pcm/*.json; do
      echo "Content of PCM backup file ${file#/cfg/pcm/}:"
      cat "$file"
   done
}

start_service() {
    register_service ${name} ${PROG} ${PROG_OPTIONS}
}

stop_service() {
    deregister_service ${name}
}

debuginfo() {
    process_debug_info ${datamodel_root}
    pcm_content
}
