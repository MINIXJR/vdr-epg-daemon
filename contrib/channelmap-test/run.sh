#!/bin/bash
#
# test of the changes of the channelmap.conf against a TEST database (call from the source root after 'make')
#
#   epgd is started twice, before and after a change of the channelmap.conf, then the channels of the
#   timers are checked. It replaces the channelmap, the channellist and the timers of the database,
#   never use a real one. The name of the database has to contain 'test'
#
#   CONF   config directory of a test epgd, its channelmap.conf isn't changed (a copy of the directory is used)
#

CONF=${CONF:?set CONF to the config directory of a test epgd}
WORK=${WORK:-${TMPDIR:-/tmp}/channelmap-test}

rm -rf "$WORK/etc"
mkdir -p "$WORK/etc" "$WORK/plugins"
cp -r "$CONF"/. "$WORK/etc/"
cp configs/epg.dat "$WORK/etc/"

confValue() { sed -n "s/^ *$1 *= *//p" "$WORK/etc/epgd.conf" | tail -1 | sed 's/[[:space:]]*$//'; }

DB_HOST=$(confValue DbHost)
DB_PORT=$(confValue DbPort)
DB_NAME=$(confValue DbName)

# with 'localhost' the client library takes the default socket and ignores the port

if [ "${DB_PORT:-3306}" = 3306 ] || [ "${DB_HOST:-localhost}" = localhost ] || [[ "$DB_NAME" != *test* ]]; then
   echo "refusing to run: '$CONF/epgd.conf' needs a DbName with 'test', a DbPort other than 3306 and an address as DbHost"
   exit 2
fi

sql() { MYSQL_PWD="$(confValue DbPass)" mariadb --no-defaults -N -B -h"$DB_HOST" -P"$DB_PORT" -u"$(confValue DbUser)" "$DB_NAME" -e "$1"; }

passed=0
failed=0

is()
{
   if [ "$2" = "$3" ]; then
      passed=$((passed+1)); echo "ok   - $1"
   else
      failed=$((failed+1)); echo "FAIL - $1: expected '$2', got '$3'"
   fi
}

# load the channelmap by a start of epgd, stopped as soon as it is applied

load()
{
   printf '%s\n' "$@" >"$WORK/etc/channelmap.conf"
   ./epgd -n -t -l 7 -c "$WORK/etc" -p "$WORK/plugins" -i "$WORK/pid" >"$WORK/epgd.log" 2>&1 </dev/null &
   local pid=$!

   for i in $(seq 1 100); do
      grep -q "channel mappings read" "$WORK/epgd.log" && [ "$(sql "select count(*) from channelmap where updflg <> 'S'")" = 0 ] && break
      kill -0 $pid 2>/dev/null || break
      sleep 0.2
   done

   kill $pid 2>/dev/null
   wait $pid
   cat "$WORK/epgd.log" >>"$WORK/all.log"
   grep -q "channel mappings read" "$WORK/epgd.log" || { echo "epgd didn't load the channelmap, see '$WORK/epgd.log'"; exit 2; }
}

timer()  { sql "insert into timers set id = $1, vdruuid = 'any', eventid = 0, channelid = '$2', state = 'D', action = 'A', active = 0"; }
event()  { sql "insert into events set masterid = $1, useid = $1, eventid = $1, source = '$2', channelid = '$3', updflg = 'A', title = 'test', starttime = unix_timestamp() + 86400, duration = 3600, inssp = 1, updsp = 1"; }
events() { sql "select count(*) from events where channelid = '$1' and source = '$2'"; }
chan()   { sql "select channelid from timers where id = $1"; }

: >"$WORK/all.log"
sql "delete from channelmap; delete from channellist; delete from timers; delete from events"

load "vdr:000 = C-1-1-1" "vdr:000 = C-1-1-2" "tvm:5 = C-1-1-3" "vdr:000 = C-1-1-4" \
     "vdr:000 = C-1-1-6" "tvm:6 = C-1-1-6" "tvm:7 = C-1-1-7" "vdr:000 = C-1-1-8"
timer 1 C-1-1-1
timer 2 C-1-1-2
timer 3 C-1-1-3
timer 6 C-1-1-6
timer 7 C-1-1-7
event 6 vdr C-1-1-6

# channel 1 is replaced by the new channel 11, the channelid of the provider's channel 5 changes from 3 to 13
# channel 6 with a line of the provider and one without changes to 16, channel 7 is removed and its provider's
#   channel is assigned to the existing channel 8

load "vdr:000 = C-1-1-11" "vdr:000 = C-1-1-2" "tvm:5 = C-1-1-13" "vdr:000 = C-1-1-4" \
     "vdr:000 = C-1-1-16" "tvm:6 = C-1-1-16" "tvm:7 = C-1-1-8"

is "removed channel without provider isn't renamed to a new one" C-1-1-1  "$(chan 1)"
is "unchanged channel"                                           C-1-1-2  "$(chan 2)"
is "changed channelid of a provider's channel is taken over"     C-1-1-13 "$(chan 3)"
is "changed channelid of a channel with two lines"               C-1-1-16 "$(chan 6)"
is "DVB events of this channel are kept"                         1        "$(events C-1-1-16 vdr)"
is "removed channel isn't renamed to an existing one"            C-1-1-7  "$(chan 7)"
is "channelmap" "C-1-1-11/vdr C-1-1-13/tvm C-1-1-16/tvm C-1-1-16/vdr C-1-1-2/vdr C-1-1-4/vdr C-1-1-8/tvm" \
   "$(sql "select group_concat(concat(channelid, '/', source) order by channelid, source separator ' ') from channelmap")"

echo "$passed passed, $failed failed"
[ "$failed" = 0 ]
