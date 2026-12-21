#!/bin/bash
#
# test of the epghttpd endpoints data/timerconflicts, data/check-timer and data/move-timer
#   against a TEST database (copy of real data) with a TEST epghttpd (call from the source root)
#
#   never run it against the production database or epghttpd: data/move-timer writes to the
#   database (the moved timer is restored at the end)
#

SRC=${SRC:-$(pwd)}
CONF=${CONF:-/usr/local/src/user/CLAUDE_TMP/tcc-test/etc}
WORK=${WORK:-/usr/local/src/user/CLAUDE_TMP/tcc-test}
TIMER_ID=${TIMER_ID:-13371}             # timer of the 23.12. DMAX conflict on vdrserver

confValue() { sed -n "s/^ *$1 *= *//p" "$CONF/epgd.conf" | tail -1; }

DB_HOST=$(confValue DbHost)
DB_PORT=$(confValue DbPort)
DB_NAME=$(confValue DbName)
DB_USER=$(confValue DbUser)
DB_PASS=$(confValue DbPass)
HTTP_PORT=$(confValue HttpPort)
HTTP_DEVICE=$(confValue HttpDevice)
HTTP_IP=${HTTP_IP:-$(ip -4 -o addr show "$HTTP_DEVICE" | awk '{ sub("/.*", "", $4); print $4; exit }')}
URL="http://$HTTP_IP:$HTTP_PORT/data"

# refuse anything which looks like the production setup

if [ "$DB_PORT" = "3306" ] || [ "$HTTP_PORT" = "9999" ] || [ -z "$DB_PORT" ] || [ -z "$HTTP_PORT" ]; then
   echo "refusing to run: '$CONF/epgd.conf' isn't a test config (DbPort '$DB_PORT', HttpPort '$HTTP_PORT')"
   exit 2
fi

sql() { mariadb -N -B -h"$DB_HOST" -P"$DB_PORT" -u"$DB_USER" -p"$DB_PASS" "$DB_NAME" -e "$1"; }

failed=0
passed=0

check()
{
   if [ "$2" = "true" ]; then
      passed=$((passed+1))
      echo "ok   - $1"
   else
      failed=$((failed+1))
      echo "FAIL - $1 ($3)"
   fi
}

post() { curl -s -o "$WORK/out.json" -w '%{http_code}' -H 'Content-Type: application/json' -d "$2" "$URL/$1"; }

# epghttpd doesn't alter tables, a database without the column of epg.dat has to be validated by epgd first

if [ -z "$(sql "show columns from vdrs like 'keeplivetuner'")" ]; then
   echo "column vdrs.keeplivetuner missing in the test database, add it first (epgd adds it at start)"
   exit 2
fi

# the VDRs of the test database are the real ones, epghttpd triggers them by SVDRP (data/move-timer
#   does) -> switch that off in the test database for good

sql "update vdrs set svdrp = 0 where svdrp > 0"

if [ "$(sql "select count(*) from vdrs where svdrp > 0")" != "0" ]; then
   echo "can't switch off the SVDRP triggers of the test database, aborting"
   exit 2
fi

# start the test epghttpd

"$SRC/epghttpd" -n -t -c "$CONF" -l 7 -i "$WORK/pid" >"$WORK/httpd.log" 2>&1 </dev/null &
HTTPD=$!
trap 'kill $HTTPD 2>/dev/null; wait $HTTPD 2>/dev/null' EXIT

for i in $(seq 1 30); do
   curl -s -o /dev/null "$URL/vdrs" && break
   sleep 1
done

if [ "$(curl -s -o /dev/null -w '%{http_code}' "$URL/vdrs")" != "200" ]; then
   echo "test epghttpd doesn't answer at $URL, see '$WORK/httpd.log'"
   exit 2
fi

# ------------------------------------------
# data/timerconflicts

curl -s "$URL/timerconflicts" >"$WORK/conflicts.json"
conflict=$(jq -c --argjson id "$TIMER_ID" '[.conflicts[] | select(any(.timers[]; .id == $id))][0]' "$WORK/conflicts.json")

check "conflict of timer $TIMER_ID found" "$( [ -n "$conflict" ] && [ "$conflict" != "null" ] && echo true)" "$conflict"
check "conflict has kind" "$(jq -r '.kind == "devices" or .kind == "livetuner"' <<<"$conflict")" "$(jq -c .kind <<<"$conflict")"
check "conflict has a proposal" "$(jq -r '.proposal >= 0' <<<"$conflict")" "$(jq -c .proposal <<<"$conflict")"
check "proposal names another VDR" \
      "$(jq -r '.options[.proposal] as $o | $o.vdruuid != .vdruuid and $o.fits and $o.solves' <<<"$conflict")" \
      "$(jq -c '.options[.proposal]' <<<"$conflict")"
check "options have all fields" \
      "$(jq -r '.options | length > 0 and all(.[]; has("id") and has("vdruuid") and has("vdrname") and has("fits")
                and has("reason") and has("wakeup") and has("solves"))' <<<"$conflict")"
check "options only name VDRs shared in web, never the row of epgd" \
      "$(jq -r --arg shared "$(sql "select group_concat(uuid) from vdrs where shareinweb = 1 and uuid != 'epgd'")" \
         '($shared | split(",")) as $s | all(.options[]; .vdruuid as $u | $s | index($u))' <<<"$conflict")" \
      "$(jq -c '[.options[].vdruuid] | unique' <<<"$conflict")"
check "old fields unchanged" \
      "$(jq -r 'has("vdruuid") and has("start") and all(.timers[]; has("id") and has("channelid") and has("file")
                and has("start") and has("end"))' <<<"$conflict")"

# ------------------------------------------
# data/check-timer

#   the test database has no events -> the times of the timer (as adopted by its VDR) like the dialog
#   sends them for a timer without event

row=$(sql "select vdruuid, channelid, day, starttime, endtime, eventid from timers where id = $TIMER_ID")
read -r vdr channel day start end event <<<"$row"
times="\"day\":$day,\"starttime\":$start,\"endtime\":$end"

code=$(post check-timer "{\"vdruuid\":\"$vdr\",\"channelid\":\"$channel\",$times,\"weekdays\":0}")
check "check-timer copy of $TIMER_ID: HTTP 200" "$( [ "$code" = "200" ] && echo true)" "$code"
check "check-timer copy of $TIMER_ID: doesn't fit" "$(jq -r '.fits == false' "$WORK/out.json")" "$(jq -c . "$WORK/out.json")"
check "check-timer copy of $TIMER_ID: reason conflict" "$(jq -r '.reason == "conflict"' "$WORK/out.json")" "$(jq -c .reason "$WORK/out.json")"
check "check-timer copy of $TIMER_ID: conflicts with $TIMER_ID" \
      "$(jq -r --argjson id "$TIMER_ID" 'any(.conflicts[]; .id == $id)' "$WORK/out.json")"
check "check-timer copy of $TIMER_ID: alternatives" \
      "$(jq -r --arg vdr "$vdr" '(.alternatives | length >= 1) and all(.alternatives[]; .vdruuid != $vdr)' "$WORK/out.json")"

# alternatives ordered like proposals: running VDRs first, then fewer timers during the timer
#   (load from the timer rows with DAY, as the conflict check reads them; all VDRs of the test data
#   except the own one are off, so the load decides)

cp "$WORK/out.json" "$WORK/check-alternatives.json"
alts=$(jq -r '[.alternatives[].vdruuid] | join(",")' "$WORK/out.json")
expected=$(sql "select group_concat(v.uuid order by v.state = 'attached' desc, ifnull(n.cnt, 0), v.uuid separator ',')
                from vdrs v left join
                   (select vdruuid, count(*) cnt from timers
                       where state in ('P','R','U') and active = 1 and action not in ('D','T') and day is not null
                         and day + floor(starttime/100)*3600 + mod(starttime,100)*60 < $day + floor($end/100)*3600 + mod($end,100)*60
                         and day + floor(endtime/100)*3600 + mod(endtime,100)*60 + if(endtime < starttime, 86400, 0)
                             > $day + floor($start/100)*3600 + mod($start,100)*60
                       group by vdruuid) n on n.vdruuid = v.uuid
                where v.uuid in ($(jq -r '[.alternatives[].vdruuid | "'"'"'" + . + "'"'"'"] | join(",")' "$WORK/out.json"))")
check "check-timer copy of $TIMER_ID: alternatives ordered by running VDR and load" \
      "$( [ -n "$alts" ] && [ "$alts" = "$expected" ] && echo true)" "got $alts, expected $expected"

# fixed order of the target VDRs (parameter timerVdrOrder): the reversed names of the alternatives
#   above beat running and load, the parameter is restored afterwards

names=$(jq -r '[.alternatives[].vdrname] | join(",")' "$WORK/out.json")
reversed=$(jq -r '[.alternatives[].vdrname] | reverse | join(",")' "$WORK/out.json")
oldOrder=$(sql "select ifnull(value,'') from parameters where owner = 'epgd' and name = 'timerVdrOrder'")
hadOrder=$(sql "select count(*) from parameters where owner = 'epgd' and name = 'timerVdrOrder'")

sql "replace into parameters (owner, name, value, inssp, updsp) values ('epgd', 'timerVdrOrder', ' ${reversed^^} ', unix_timestamp(), unix_timestamp())"
code=$(post check-timer "{\"vdruuid\":\"$vdr\",\"channelid\":\"$channel\",$times,\"weekdays\":0}")
got=$(jq -r '[.alternatives[].vdrname] | join(",")' "$WORK/out.json")

if [ "$hadOrder" = "1" ]; then
   sql "update parameters set value = '$oldOrder' where owner = 'epgd' and name = 'timerVdrOrder'"
else
   sql "delete from parameters where owner = 'epgd' and name = 'timerVdrOrder'"
fi

check "check-timer copy of $TIMER_ID: alternatives in the order of timerVdrOrder '${reversed^^}'" \
      "$( [ "$(jq -r '.alternatives | length' "$WORK/out.json")" -ge 2 ] && [ "$got" = "$reversed" ] && echo true)" \
      "$code got $got, expected $reversed (without order $names)"
check "timerVdrOrder restored" \
      "$( [ "$(sql "select count(*) from parameters where owner = 'epgd' and name = 'timerVdrOrder'")" = "$hadOrder" ] \
          && [ "$(sql "select ifnull(value,'') from parameters where owner = 'epgd' and name = 'timerVdrOrder'")" = "$oldOrder" ] && echo true)"

# the parameter timerVdrOrder accepts up to 8 names of 1-20 characters (getParameter() copies it
#   unbounded), an invalid value is rejected and keeps the stored one, a valid one is restored afterwards

saveOrder() { post save-parameters "{\"parameters\":[{\"owner\":\"epgd\",\"name\":\"timerVdrOrder\",\"value\":\"$1\"}]}"; }
storedOrder() { sql "select ifnull(value,'') from parameters where owner = 'epgd' and name = 'timerVdrOrder'"; }

name20=abcdefghijklmnopqrst
eight=$name20,$name20,$name20,$name20,$name20,$name20,$name20,$name20

code=$(saveOrder "$eight,x")
check "timerVdrOrder with 9 names: rejected (HTTP 409), value kept" \
      "$( [ "$code" = "409" ] && [ "$(storedOrder)" = "$oldOrder" ] && echo true)" "$code '$(storedOrder)'"
code=$(saveOrder "vdr1,${name20}u")
check "timerVdrOrder with a name of 21 characters: rejected (HTTP 409), value kept" \
      "$( [ "$code" = "409" ] && [ "$(storedOrder)" = "$oldOrder" ] && echo true)" "$code '$(storedOrder)'"
code=$(saveOrder "$eight")
check "timerVdrOrder with 8 names of 20 characters: stored" \
      "$( [ "$code" = "200" ] && [ "$(storedOrder)" = "$eight" ] && echo true)" "$code '$(storedOrder)'"

if [ "$hadOrder" = "1" ]; then
   sql "update parameters set value = '$oldOrder' where owner = 'epgd' and name = 'timerVdrOrder'"
else
   sql "delete from parameters where owner = 'epgd' and name = 'timerVdrOrder'"
fi

check "timerVdrOrder restored after the format checks" \
      "$( [ "$(sql "select count(*) from parameters where owner = 'epgd' and name = 'timerVdrOrder'")" = "$hadOrder" ] \
          && [ "$(storedOrder)" = "$oldOrder" ] && echo true)"

# a target VDR without published devices: listed in the options with reason 'devices' (a running
#   timer: 'running'), never an alternative of check-timer; its devices are hidden by another
#   VDRUUID and restored afterwards

hidden=$(jq -r '.alternatives[-1].vdruuid // empty' "$WORK/check-alternatives.json")

if [ -z "$hidden" ]; then
   check "a VDR to hide the devices of" "" "no alternative of check-timer"
else
   devices=$(sql "select count(*) from vdrdevices where vdruuid = '$hidden'")
   trap 'kill $HTTPD 2>/dev/null; wait $HTTPD 2>/dev/null; sql "update vdrdevices set vdruuid = '"'"'$hidden'"'"' where vdruuid = '"'"'x-$hidden'"'"'"' EXIT
   sql "update vdrdevices set vdruuid = 'x-$hidden' where vdruuid = '$hidden'"

   curl -s "$URL/timerconflicts" >"$WORK/conflicts-nodevices.json"
   code=$(post check-timer "{\"vdruuid\":\"$vdr\",\"channelid\":\"$channel\",$times,\"weekdays\":0}")

   sql "update vdrdevices set vdruuid = '$hidden' where vdruuid = 'x-$hidden'"
   trap 'kill $HTTPD 2>/dev/null; wait $HTTPD 2>/dev/null' EXIT

   noDev=$(jq -c --argjson id "$TIMER_ID" --arg u "$hidden" \
           '[.conflicts[] | select(any(.timers[]; .id == $id))][0] | [.options[] | select(.vdruuid == $u)]' "$WORK/conflicts-nodevices.json")
   check "VDR $hidden without devices: one option per conflict timer, none fits, reason devices or running" \
         "$(jq -r 'length > 0 and all(.[]; .fits == false and (.reason == "devices" or .reason == "running"))
                   and any(.[]; .reason == "devices")' <<<"$noDev")" "$noDev"
   check "VDR $hidden without devices: not an alternative of check-timer" \
         "$(jq -r --arg u "$hidden" '.fits == false and all(.alternatives[]; .vdruuid != $u)' "$WORK/out.json")" \
         "$code $(jq -c .alternatives "$WORK/out.json")"
   check "devices of $hidden restored" \
         "$( [ "$(sql "select count(*) from vdrdevices where vdruuid = '$hidden'")" = "$devices" ] \
             && [ "$(sql "select count(*) from vdrdevices where vdruuid = 'x-$hidden'")" = "0" ] && echo true)"
fi

code=$(post check-timer "{\"id\":$TIMER_ID,\"vdruuid\":\"any\",\"channelid\":\"$channel\",$times,\"weekdays\":0}")
check "check-timer $TIMER_ID on 'any': fits, no alternatives" \
      "$(jq -r '.fits == true and (.alternatives | length == 0)' "$WORK/out.json")" "$code $(jq -c . "$WORK/out.json")"

code=$(post check-timer "{\"vdruuid\":\"$vdr\",\"channelid\":\"$channel\",\"starttime\":1115,\"endtime\":1245,\"weekdays\":127}")
check "check-timer weekly without day: fits" "$(jq -r '.fits == true' "$WORK/out.json")" "$code $(jq -c . "$WORK/out.json")"

code=$(post check-timer "{\"id\":$TIMER_ID,\"vdruuid\":\"$vdr\",\"channelid\":\"$channel\",$times,\"weekdays\":0}")
check "check-timer $TIMER_ID itself (ignored): still conflicts with the other timers" \
      "$(jq -r --argjson id "$TIMER_ID" '.fits == false and all(.conflicts[]; .id != $id)' "$WORK/out.json")" "$code $(jq -c . "$WORK/out.json")"

code=$(post check-timer "{\"vdruuid\":\"$vdr\",\"channelid\":\"$channel\",\"eventid\":999999999,\"weekdays\":0}")
check "check-timer unknown event: HTTP 404" "$( [ "$code" = "404" ] && echo true)" "$code"

code=$(post check-timer "{\"vdruuid\":\"no-such-vdr\",\"channelid\":\"$channel\",$times,\"weekdays\":0}")
check "check-timer unknown VDR: HTTP 400" "$( [ "$code" = "400" ] && echo true)" "$code"

# ------------------------------------------
# data/move-timer

code=$(post move-timer '{"id":999999999,"vdruuid":"'"$vdr"'"}')
check "move-timer unknown id: HTTP 404" \
      "$( [ "$code" = "404" ] && jq -e '.result.message == "Timer (999999999) not found"' "$WORK/out.json" >/dev/null && echo true)" \
      "$code $(jq -c . "$WORK/out.json")"

code=$(post move-timer "{\"id\":$TIMER_ID,\"vdruuid\":\"$vdr\"}")
check "move-timer to the same VDR: HTTP 400" "$( [ "$code" = "400" ] && echo true)" "$code"

code=$(post move-timer "{\"id\":$TIMER_ID,\"vdruuid\":\"no-such-vdr\"}")
check "move-timer to an unknown VDR: HTTP 400" "$( [ "$code" = "400" ] && echo true)" "$code"

# move the proposed timer, check the rows and restore them

moveId=$(jq -r '.options[.proposal].id // empty' <<<"$conflict")
target=$(jq -r '.options[.proposal].vdruuid // empty' <<<"$conflict")

if [ -z "$moveId" ] || [ -z "$target" ]; then
   echo "FAIL - no proposal to move, skipping the move checks"
   echo "$passed passed, $((failed+1)) failed"
   exit 1
fi

before=$(sql "select action, ifnull(source,'NULL'), doneid, ifnull(priority,'NULL'), ifnull(lifetime,'NULL'),
              ifnull(wakeuphours,'NULL') from timers where id = $moveId")
read -r oldAction oldSource doneId prio life wake <<<"$before"
maxId=$(sql "select max(id) from timers")

code=$(post move-timer "{\"id\":$moveId,\"vdruuid\":\"$target\"}")
check "move-timer $moveId to the proposed VDR: HTTP 200" "$( [ "$code" = "200" ] && echo true)" "$code $(jq -c . "$WORK/out.json")"

new=$(sql "select count(*), max(id) from timers where id > $maxId and action = 'C' and vdruuid = '$target'
           and doneid = $doneId and ifnull(priority,'NULL') = '$prio' and ifnull(lifetime,'NULL') = '$life'
           and ifnull(wakeuphours,'NULL') = '$wake'")
read -r newCount newId <<<"$new"
check "exactly one new 'C' row on the target VDR with doneid $doneId, priority, lifetime, wakeup kept" \
      "$( [ "$newCount" = "1" ] && [ "$(sql "select count(*) from timers where id > $maxId")" = "1" ] && echo true)" "$new"
check "old row $moveId has action 'D'" "$( [ "$(sql "select action from timers where id = $moveId")" = "D" ] && echo true)"

code=$(post move-timer "{\"id\":$moveId,\"vdruuid\":\"$target\"}")
check "move-timer of the moved timer again: HTTP 404, no new row" \
      "$( [ "$code" = "404" ] && [ "$(sql "select count(*) from timers where id > $maxId")" = "1" ] && echo true)" "$code"

# restore independent of the checks above: every row the move created and the old row

sql "delete from timers where id > $maxId"
sql "update timers set action = '$oldAction', source = nullif('$oldSource', 'NULL') where id = $moveId"

check "timer $moveId restored" \
      "$( [ "$(sql "select concat(action, ifnull(source,'NULL')) from timers where id = $moveId")" = "$oldAction$oldSource" ] \
          && [ "$(sql "select count(*) from timers where id > $maxId")" = "0" ] && echo true)"

# ------------------------------------------
# running timer: $TIMER_ID as recording (STATE 'R', restored at the end)

oldState=$(sql "select state from timers where id = $TIMER_ID")
trap 'kill $HTTPD 2>/dev/null; wait $HTTPD 2>/dev/null; sql "update timers set state = '"'"'$oldState'"'"' where id = $TIMER_ID"' EXIT
sql "update timers set state = 'R' where id = $TIMER_ID"

curl -s "$URL/timerconflicts" >"$WORK/conflicts-running.json"
conflict=$(jq -c --argjson id "$TIMER_ID" '[.conflicts[] | select(any(.timers[]; .id == $id))][0]' "$WORK/conflicts-running.json")

check "recording $TIMER_ID: its options don't fit, reason running" \
      "$(jq -r --argjson id "$TIMER_ID" '[.options[] | select(.id == $id)] | length > 0 and all(.[]; .fits == false and .reason == "running")' <<<"$conflict")" \
      "$(jq -c --argjson id "$TIMER_ID" '[.options[] | select(.id == $id)]' <<<"$conflict")"
check "recording $TIMER_ID: not the proposal" \
      "$(jq -r --argjson id "$TIMER_ID" '.proposal < 0 or .options[.proposal].id != $id' <<<"$conflict")" "$(jq -c .proposal <<<"$conflict")"

maxId=$(sql "select max(id) from timers")
code=$(post move-timer "{\"id\":$TIMER_ID,\"vdruuid\":\"$target\"}")
check "move-timer of recording $TIMER_ID: HTTP 400, no new row" \
      "$( [ "$code" = "400" ] && jq -e '.result.message | test("is recording")' "$WORK/out.json" >/dev/null \
          && [ "$(sql "select count(*) from timers where id > $maxId")" = "0" ] && echo true)" "$code $(jq -c . "$WORK/out.json")"
sql "delete from timers where id > $maxId"

code=$(post check-timer "{\"id\":$TIMER_ID,\"vdruuid\":\"$vdr\",\"channelid\":\"$channel\",$times,\"weekdays\":0}")
check "check-timer of recording $TIMER_ID: fits (nothing to move)" \
      "$(jq -r '.fits == true and (.alternatives | length == 0)' "$WORK/out.json")" "$code $(jq -c . "$WORK/out.json")"

sql "update timers set state = '$oldState' where id = $TIMER_ID"
check "timer $TIMER_ID state restored" "$( [ "$(sql "select state from timers where id = $TIMER_ID")" = "$oldState" ] && echo true)"

echo "$passed passed, $failed failed"
[ $failed -eq 0 ]
