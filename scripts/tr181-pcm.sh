#!/bin/sh
[ -f /etc/environment ] && source /etc/environment
ulimit -c ${ULIMIT_CONFIGURATION:-0}

case $1 in
    start|boot)
        pcm-manager -D
        ;;
    stop)
        if [ -f /var/run/pcm-manager.pid ]; then
            kill `cat /var/run/pcm-manager.pid`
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
