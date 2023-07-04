#!/bin/sh
[ -f /etc/environment ] && source /etc/environment
ulimit -c ${ULIMIT_CONFIGURATION:-0}
name="pcm-manager"

case $1 in
    start|boot)
        pcm-manager -D
        ;;
    stop|shutdown)
        if [ -f /var/run/${name}.pid ]; then
            kill `cat /var/run/${name}.pid`
        else
            killall ${name}
        fi
        ;;
    debuginfo)
        ubus-cli "X_PRPL-COM_PersistentConfiguration.?"
        ;;
    restart)
        $0 stop
        $0 start
        ;;
    log)
        echo "TODO log pcm-manager"
        ;;
    *)
        echo "Usage : $0 [start|boot|stop|debuginfo|log]"
        ;;
esac
