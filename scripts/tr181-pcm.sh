#!/bin/sh
ulimit -c unlimited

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
        echo "TODO debuginfo"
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
