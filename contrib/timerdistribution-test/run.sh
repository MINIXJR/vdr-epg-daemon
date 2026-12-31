#!/bin/bash
#
# test of the timer distribution against a TEST database (call from the source root after 'make')
#
#   it replaces the content of the database, never use a real one. The database needs the
#   current tables (created by epgd or by a dump without data)
#
#   run.sh [group ...]     create, move, recheck, former, web or all of them (default)
#

DB_HOST=${DB_HOST:-127.0.0.1}
DB_PORT=${DB_PORT:-33077}
DB_NAME=${DB_NAME:-dist}
DB_USER=${DB_USER:-root}
DB_PASS=${DB_PASS:-}
WORK=${WORK:-${TMPDIR:-/usr/local/src/user/CLAUDE_TMP}/timerdistribution-test}

if [ "$DB_PORT" = 3306 ] || [ "$DB_NAME" = epg2vdr ]; then
   echo "refusing to run: this looks like the production database"
   exit 2
fi

mkdir -p "$WORK/conf"
cp configs/epg.dat configs/recording.py "$WORK/conf/"
DRIVER="$WORK/driver-$DB_NAME"

g++ -std=c++17 -ggdb -Wall $(mariadb_config --cflags) $(python3-config --includes) -D_GNU_SOURCE -D__STDC_FORMAT_MACROS -DUSEUUID -DUSEMD5 \
    -DUSELIBXML -DUSELIBARCHIVE -DUSEJSON -DUSEGUNZIP $(xml2-config --cflags) -I. contrib/timerdistribution-test/driver.cc $DRIVER_SRC -o "$DRIVER" \
    -L./lib -lhorchi $(python3-config --embed --ldflags --libs) -lrt -lz -larchive -lcrypto -luuid $(mariadb_config --libs) \
    -ljansson -lcurl -lxml2 -lxslt -lexslt || exit 2

sql()    { mariadb --no-defaults -N -B -h"$DB_HOST" -P"$DB_PORT" -u"$DB_USER" ${DB_PASS:+-p"$DB_PASS"} "$DB_NAME" -e "$1"; }
driver()
{
   echo "start" >>"$WORK/$DB_NAME.log"
   "$DRIVER" "$WORK/conf" "$DB_HOST" "$DB_PORT" "$DB_NAME" "$DB_USER" "$DB_PASS" "$@" 2>&1 | tee -a "$WORK/$DB_NAME.log"
}

passed=0
failed=0
expected=0   # database errors provoked by the tests

is()
{
   if [ "$2" = "$3" ]; then
      passed=$((passed+1))
      echo "ok   - $1"
   else
      failed=$((failed+1))
      echo "FAIL - $1 (expected '$2', got '$3')"
   fi
}

DAY=$(date -d "2 days 12:00" +%s)      # start of the test broadcasts

# VDRs A, B and C with one tuner each, channels Ca, Cb and Cc on different transponders

reset()
{
   sql "set foreign_key_checks = 0; truncate timers; truncate timersdone; truncate timersdonerules; truncate searchtimers; truncate useevents; truncate vdrs;
        truncate vdrdevices; truncate vdrchannels; truncate parameters; truncate channelmap; truncate messages;
        insert into parameters (owner, name, value) values ('epgd', 'timerVdrOrder', 'A,B,C'), ('epgd', 'timerWakeupHours', '48'),
                                                           ('epgd', 'timerDistribution', '${1:-1}');
        insert into channelmap (extid, channelid, source, channelname, visible, ord, unknownatvdr)
           values ('Ca', 'Ca', 't', 'Ca', 1, 1, 0), ('Cb', 'Cb', 't', 'Cb', 1, 2, 0), ('Cc', 'Cc', 't', 'Cc', 1, 3, 0), ('Cz', 'Cz', 't', 'Cz', 1, 4, 0);"
   for v in A B C; do
      sql "insert into vdrs (uuid, name, state, shareinweb, svdrp, mac, keeplivetuner) values ('uuid$v', '$v', 'attached', 1, 0, '00:00:00:00:00:00', 0);
           insert into vdrdevices (vdruuid, device, bondgroup) values ('uuid$v', 1, 0);
           insert into vdrchannels (vdruuid, channelid, device, transponder, bondkey)
              values ('uuid$v', 'Ca', 1, 'T1', ''), ('uuid$v', 'Cb', 1, 'T2', ''), ('uuid$v', 'Cc', 1, 'T3', '');"
   done
}

event() # <id> <channel> <title> <offset in minutes> [duration in minutes]
{
   sql "insert into useevents (cnt_source, cnt_channelid, cnt_eventid, cnt_masterid, cnt_useid, sub_eventid, cnt_updflg, sub_title,
                               sub_comptitle, sub_shorttext, sub_compshorttext, cnt_starttime, cnt_duration)
           values ('t', '$2', $1, $1, $1, $1, 'A', '$3', '$3', 'part$1', 'PART$1', $((DAY + $4*60)), $((${5:-60}*60)))"
}

search() # <id> <title> <vdr uuid>
{
   sql "insert into searchtimers (id, name, active, expression, searchmode, searchfields, repeatfields, state, vdruuid, type, namingmode, modsp, lastrun)
           values ($1, '$2', 1, '$2', 1, 1, 3, '', '$3', 'R', 0, unix_timestamp(), 0)"
}

timer() # <id> <vdr> <event id> <channel> <search timer> <done id> <offset> [source]: taken by its VDR, with margins of 5 minutes
{
   local s=$((DAY + ($7-5)*60)) e=$((DAY + ($7+65)*60))

   sql "insert into timers (id, vdruuid, eventid, channelid, evtstarttime, source, type, state, action, active, day, starttime, endtime,
                            file, autotimerid, doneid, weekdays, inssp)
           values ($1, 'uuid$2', $3, '$4', $((DAY + $7*60)), '${8:-epgd}', 'R', 'P', 'A', 1, unix_timestamp(from_unixtime($s, '%Y-%m-%d')),
                   from_unixtime($s, '%H%i'), from_unixtime($e, '%H%i'), 'timer$1', $5, $6, 0, unix_timestamp());
        insert into timersdone (id, state, source, title, comptitle, shorttext, compshorttext, autotimerid, timerid, starttime)
           values ($6, 'C', 'epgd', 't', 't', 'done$6', 'DONE$6', $5, $1, $((DAY + $7*60)))"
}

take()   { sql "update timers set action = 'A', state = 'P' where id = $1"; }
rows()   { sql "select concat(id, vdruuid, state, action) from timers order by id" | sed 's/uuid//' | tr '\n' ' ' | sed 's/ $//'; }
byEvent() { sql "select vdruuid from timers where eventid = $1" | tr '\n' ' ' | sed 's/ $//'; }
dones()  { sql "select state from timersdone order by id" | tr '\n' ' ' | sed 's/ $//'; }

# ------------------------------------------
# new timers

create()
{
   echo "== switched off"
   reset 0
   event 1 Ca first 0; search 1 first any
   driver search >/dev/null
   is "timer for 'any' as before" any "$(byEvent 1)"

   echo "== two broadcasts at the same time"
   reset
   event 1 Ca first 0; event 2 Cb second 0; search 1 first any; search 2 second any
   driver search >/dev/null
   is "different VDRs" "uuidA uuidB" "$(printf "%s\n" "$(byEvent 1)" "$(byEvent 2)" | sort | xargs)"     # the order of the search timers isn't fixed
   is "both with done entry" 2 "$(sql "select count(*) from timers t join timersdone d on d.id = t.doneid and d.timerid = t.id where d.state = 'Q'")"
   driver search >/dev/null
   is "second run creates nothing" 2 "$(sql "select count(*) from timers")"

   echo "== more broadcasts than VDRs"
   reset
   for i in 1 2 3 4; do event $i C$(echo abcb | cut -c$i) all $((i*5)); done
   # 10 minutes between two broadcasts of the same channel, otherwise they count as the same one

   sql "update useevents set cnt_starttime = $DAY + if(cnt_useid = 4, 600, 0)"
   sql "update vdrchannels set transponder = concat('T', device, channelid, vdruuid)"
   event 5 Ca other 10; search 1 all any; search 2 other any
   driver search >/dev/null
   is "all created" 5 "$(sql "select count(*) from timers where vdruuid like 'uuid%'")"

   echo "== duration"
   reset 0
   event 1 Ca first 0 45; event 2 Ca first 100 60; event 3 Ca first 200 100; event 4 Ca first 400 125; search 1 first uuidA
   sql "update searchtimers set durationmin = 60, durationmax = 100"
   driver search >/dev/null
   is "only the ones within the limits" "2 3" "$(sql "select eventid from timers order by eventid" | xargs)"

   echo "== fixed VDR"
   reset
   event 1 Ca first 0; event 2 Cb second 0; search 1 first uuidA; search 2 second uuidA
   driver search >/dev/null
   is "stays also with conflict" "uuidA uuidA" "$(byEvent 1) $(byEvent 2)"

   echo "== request refused by the VDR"
   reset
   event 1 Ca first 0; search 1 first uuidA
   driver search >/dev/null
   refuse()
   {
      sql "update timers set state = 'E', action = '${1:-F}', info = 'Error: missing event' where eventid = 1;
           update timersdone set state = 'f', info = 'Error: missing event'"
   }
   id=$(sql "select id from timers")
   fresh=$(sql "select state, action from timers" | xargs)
   refuse
   driver search >/dev/null
   is "requested again with the same timer" "$id uuidA $fresh 1" "$(sql "select id, vdruuid, state, action, retrys from timers" | xargs)"
   is "same done entry" "Q $id" "$(sql "select state, timerid from timersdone" | xargs)"
   is "old error removed from the done entry" "no info" "$(sql "select ifnull(info, 'no info') from timersdone")"
   driver search >/dev/null
   is "pending request isn't touched" "$fresh 1" "$(sql "select state, action, retrys from timers" | xargs)"
   take "$id"
   driver search >/dev/null
   is "taken timer isn't touched" "P A 1" "$(sql "select state, action, retrys from timers" | xargs)"
   for i in 1 2 3 4 5; do refuse; driver search >/dev/null; done
   is "given up after four retries" "E F 4 1" "$(sql "select state, action, retrys, (select count(*) from timersdone) from timers" | xargs)"

   echo "== request refused by the VDR, now another one is chosen"
   reset
   event 1 Ca first 0; search 1 first any
   driver search >/dev/null
   refuse
   timer 100 A 90 Cb 9 900 0
   driver search >/dev/null
   is "requested at the other VDR" "uuidB C" "$(sql "select vdruuid, action from timers where eventid = 1 and ifnull(state, '') <> 'E'" | xargs)"
   driver search >/dev/null
   is "only once" 1 "$(sql "select count(*) from timers where eventid = 1 and ifnull(state, '') <> 'E'")"

   # the other refused requests have the same state and action

   echo "== delete request of the user refused"
   reset 0
   event 1 Ca first 0; search 1 first any
   driver search >/dev/null
   refuse
   sql "update timers set source = 'webif'"
   driver search >/dev/null
   is "stays deleted" "E F" "$(sql "select state, action from timers" | xargs)"

   echo "== timer switched off, request refused"
   reset
   event 1 Ca first 0; search 1 first uuidA
   driver search >/dev/null
   refuse
   sql "update timers set active = 0"
   driver search >/dev/null
   is "stays switched off" "E F 0" "$(sql "select state, action, active from timers" | xargs)"

   echo "== modify request refused, the VDR still has the timer"
   reset
   event 1 Ca first 0; search 1 first any
   timer 100 A 1 Ca 1 900 0
   timer 101 A 90 Cb 9 901 0
   refuse
   driver search >/dev/null
   is "no second timer at the other VDR" "100 uuidA E F" "$(sql "select id, vdruuid, state, action from timers where eventid = 1" | xargs)"

   echo "== missed broadcasts"
   reset
   for i in 1 2 3 4 5 6 7 8 10; do timer $((100+i)) A $i Ca 1 $((900+i)) 0; done
   event 4 Ca t 0; event 9 Ca t 600; search 1 t uuidA       # 9 is a repeat of 'done901'
   sql "update useevents set sub_shorttext = 'done901', sub_compshorttext = 'DONE901' where cnt_eventid = 9;
        update timersdone set starttime = unix_timestamp() - 7200, duration = 3600;
        update timersdone set starttime = unix_timestamp() - 4500 where id = 908;
        update timers set state = 'F', info = 'cleanuped' where id in (101, 107, 108, 110);
        update timers set state = 'u', action = 'C', evtstarttime = unix_timestamp() - 7200 where id = 102;
        update timers set state = 'u', action = 'C', evtstarttime = unix_timestamp() + 3600 where id = 103;
        update timers set state = 'R' where id = 105; delete from timers where id = 106;
        update vdrs set state = 'detached' where uuid = 'uuidB'; update timers set vdruuid = 'uuidB' where id = 101;
        update timers set action = 'D' where id = 104;
        update timersdone set state = 'Q' where id in (902, 903); update timersdone set state = 'R' where id = 907"
   driver search >/dev/null
   done_() { sql "select state from timersdone where id = $1"; }
   is "VDR was off" "F Not recorded, the broadcast was missed" "$(sql "select state, info from timersdone where id = 901" | xargs -d '\n' | tr '\t' ' ')"
   is "... the repeat is planned" 1 "$(sql "select count(*) from timers where eventid = 9")"
   is "never taken" F "$(done_ 902)"
   is "never taken, but broadcast postponed" Q "$(done_ 903)"
   is "delete request still open" C "$(done_ 904)"
   is "closed by epgd, but its VDR is running" C "$(done_ 910)"
   is "still recording" C "$(done_ 905)"
   is "timer is gone" F "$(done_ 906)"
   is "recorded" R "$(done_ 907)"
   is "only just over" C "$(done_ 908)"

   echo "== recording failed"
   reset
   event 1 Ca first 0; search 1 first uuidA
   driver search >/dev/null
   refuse A
   driver search >/dev/null
   is "isn't requested again" "E A" "$(sql "select state, action from timers" | xargs)"

   echo "== no VDR receives the channel"
   reset
   event 1 Cz first 0; search 1 first any
   driver search >/dev/null
   is "'any' as before" any "$(byEvent 1)"

   echo "== timer already planned by hand"
   reset
   event 1 Ca first 0; event 9 Cb hand 0; search 1 first any
   timer 100 A 9 Cb 0 100 0 webif
   driver search >/dev/null
   is "other VDR" uuidB "$(byEvent 1)"

   echo "== broadcast with a new id, the user has moved the old timer to B"
   reset
   event 11 Ca first 30; search 1 first any
   timer 100 B 1 Ca 1 100 0 webif
   sql "update timers set file = 'first~PART11'; update timersdone set comptitle = 'first', compshorttext = 'PART11'"
   driver search >/dev/null
   is "replaced at B" "uuidB webif" "$(sql "select concat(vdruuid, ' ', source) from timers where eventid = 11")"

   echo "== ... and created by epgd"
   reset
   event 11 Ca first 30; search 1 first any
   timer 100 B 1 Ca 1 100 0 epgd
   sql "update timersdone set comptitle = 'first', compshorttext = 'PART11'"
   driver search >/dev/null
   is "chosen again" "uuidA epgd" "$(sql "select concat(vdruuid, ' ', source) from timers where eventid = 11")"
}

# ------------------------------------------
# conflict of timer 1 (search timer 1) and timer 2 (search timer 2, fixed) at VDR A

conflict() # [vdr of search timer 1] [source of timer 1]
{
   reset
   event 1 Ca first 0; event 2 Cb second 0; search 1 first "${1:-any}"; search 2 second uuidA
   timer 1 A 1 Ca 1 101 0 "$2"; timer 2 A 2 Cb 2 102 0
   sql "alter table timers auto_increment = 10"
}

vps()    # timer 1 with VPS from 0 to 60, timer 2 from 65 (with its margin)
{
   conflict
   sql "update useevents set cnt_starttime = $DAY + 4200 where cnt_useid = 2;
        update timers set evtstarttime = $DAY + 4200, starttime = date_format(from_unixtime($DAY + 3900), '%H%i'),
               endtime = date_format(from_unixtime($DAY + 8100), '%H%i') where id = 2;
        update timers set vps = 1, starttime = date_format(from_unixtime($DAY), '%H%i'), endtime = date_format(from_unixtime($DAY + 3600), '%H%i') where id = 1;
        insert into parameters (owner, name, value) values ('epgd', 'timerVpsReserve', '15')"
}

move()
{
   echo "== move and take"
   conflict
   sql "update timers set priority = 77, wakeuphours = 5, tccmailcnt = 1, childlock = 1, directory = 'dir', template = 'x' where id = 1"
   is "one change" "changes: 1" "$(driver distribute | grep changes)"
   is "copy at B, old one untouched" "1APA 2APA 10BUC" "$(rows)"
   is "values of the copy" "101 77 NULL 5 epgd 1 1 dir timer1 1 Ca" \
      "$(sql "select ifnull(concat_ws(' ', doneid, priority, ifnull(lifetime, 'NULL'), wakeuphours, source, childlock, autotimerid, directory, file, active, channelid), '-') from timers where id = 10")"
   is "times of the copy are calculated by its VDR" "1 1 1 1" "$(sql "select concat_ws(' ', day is null, starttime is null, endtime is null, tccmailcnt is null) from timers where id = 10")"
   is "waits for B" "changes: 0" "$(driver distribute | grep changes)"
   take 10
   is "taken" "changes: 1" "$(driver distribute | grep changes)"
   is "old one is deleted" "1APD 2APA 10BPA" "$(rows)"
   is "done entries untouched" "C C" "$(dones)"
   sql "update timers set state = 'D', action = 'A' where id = 1"
   driver distribute distribute distribute >/dev/null
   is "stable" "1ADA 2APA 10BPA" "$(rows)"

   echo "== VPS timer, stored without margins but the recording may take longer"
   vps
   sql "update timers set vps = 0 where id = 1"
   driver distribute >/dev/null
   is "no conflict without VPS" "1APA 2APA" "$(rows)"
   vps
   driver distribute >/dev/null
   is "moved due to the reserve" "1APA 2APA 10BUC" "$(rows)"
   is "the copy uses VPS too" 1 "$(sql "select vps from timers where id = 10")"
   vps
   sql "update parameters set value = '5' where name = 'timerVpsReserve'"
   driver distribute >/dev/null
   is "smaller reserve, no conflict" "1APA 2APA" "$(rows)"
   vps
   sql "update timers set starttime = date_format(from_unixtime($DAY - 300), '%H%i'), endtime = date_format(from_unixtime($DAY + 3900), '%H%i') where id = 1;
        update parameters set value = '5' where name = 'timerVpsReserve'"
   driver distribute >/dev/null
   is "waiting for the VPS time, margins aren't extended" "1APA 2APA" "$(rows)"

   echo "== fixed VDR"
   conflict uuidA
   driver distribute >/dev/null
   is "nothing moved" "1APA 2APA" "$(rows)"

   echo "== changed by the user"
   conflict any webif
   driver distribute >/dev/null
   is "nothing moved" "1APA 2APA" "$(rows)"

   echo "== switched off"
   conflict
   sql "update parameters set value = '0' where name = 'timerDistribution'"
   driver distribute >/dev/null
   is "nothing moved" "1APA 2APA" "$(rows)"

   echo "== refused by B"
   conflict
   driver distribute >/dev/null
   sql "update timers set state = 'E', action = 'F' where id = 10; update timersdone set state = 'f', info = 'missing event' where id = 101"
   driver distribute >/dev/null
   is "done entry restored" "C -" "$(sql "select concat(state, ' ', if(ifnull(info, '') = '', '-', info)) from timersdone where id = 101")"
   is "next try at C" "1APA 2APA 10BEF 11CUC" "$(rows)"
   sql "update timers set state = 'E', action = 'F' where id = 11; update timersdone set state = 'f' where id = 101"
   driver distribute distribute >/dev/null
   is "no further try" "1APA 2APA 10BEF 11CEF" "$(rows)"
   is "done entry restored again" "C C" "$(dones)"
   is "conflict reported" "reported: 1" "$(driver mail | grep reported)"

   echo "== a failed recording isn't restored"
   conflict uuidA
   sql "update timersdone set state = 'F' where id = 101"
   driver distribute >/dev/null
   is "still failed" 1 "$(sql "select count(*) from timersdone where id = 101 and state = binary 'F'")"

   echo "== not taken in time"
   conflict
   driver distribute >/dev/null
   sql "update timers set action = 'X' where id = 2"
   local soon=$(( ($(date +%s) + 600 - DAY) ))
   sql "update useevents set cnt_starttime = cnt_starttime + $soon; update timers set evtstarttime = evtstarttime + $soon"
   sql "update timers set day = unix_timestamp(curdate()), starttime = date_format(now() + interval 10 minute, '%H%i'),
               endtime = date_format(now() + interval 70 minute, '%H%i') where id < 10"
   driver distribute >/dev/null
   is "copy withdrawn without a request" "D A" "$(sql "select concat(state, ' ', action) from timers where id = 10")"
   is "old one stays" "P A" "$(sql "select concat(state, ' ', action) from timers where id = 1")"
   is "done entry untouched" "C C" "$(dones)"

   echo "== changed by the user while the copy is open"
   conflict
   driver distribute >/dev/null
   sql "update timers set source = 'webif', action = 'M' where id = 1"
   driver distribute >/dev/null
   is "copy withdrawn" "1APM 2APA 10BDA" "$(rows)"

   echo "== ... and already taken"
   conflict
   driver distribute >/dev/null; take 10
   sql "update timers set source = 'webif', action = 'M' where id = 1"
   driver distribute >/dev/null
   is "deletion of the copy requested" "1APM 2APA 10BPD" "$(rows)"

   echo "== deleted by the user in the web frontend while the copy is open"
   conflict
   driver distribute >/dev/null
   sql "update timers set source = 'webif', action = 'D' where id = 1"
   driver distribute >/dev/null
   is "copy withdrawn" "1APD 2APA 10BDA" "$(rows)"
   is "done entry deleted" "D C" "$(dones)"

   echo "== deleted by the user at the VDR while the copy is open"
   conflict
   driver distribute >/dev/null
   sql "update timers set state = 'D' where id = 1"
   driver distribute >/dev/null
   is "copy withdrawn" "1ADA 2APA 10BDA" "$(rows)"
   is "done entry deleted" "D C" "$(dones)"

   echo "== deleted by the user in the web frontend, copy taken"
   conflict
   driver distribute >/dev/null; take 10
   sql "update timers set source = 'webif', state = 'D' where id = 1"
   driver distribute >/dev/null
   is "deletion of the copy requested" "1ADA 2APA 10BPD" "$(rows)"

   echo "== broadcast shifted while the copy is open"
   conflict
   driver distribute >/dev/null
   sql "update useevents set cnt_starttime = cnt_starttime + 1200 where cnt_useid = 1"
   driver search distribute >/dev/null
   is "old one is adjusted, copy still without own times" "0 1" \
      "$(sql "select concat((select action = 'A' from timers where id = 1), ' ', (select day is null and action = 'C' from timers where id = 10))")"

   echo "== broadcast cancelled while the copy is open"
   conflict
   driver distribute >/dev/null
   sql "delete from useevents where cnt_useid = 1"
   driver search distribute >/dev/null
   is "no active timer left" 0 "$(sql "select count(*) from timers where eventid = 1 and state in ('P','U') and action in ('A','C','M')")"

   echo "== search timer changed from 'any' to a fixed VDR"
   reset
   event 1 Ca first 0; search 1 first uuidC
   timer 1 A 1 Ca 1 101 0
   sql "alter table timers auto_increment = 10"
   driver distribute >/dev/null
   is "copy at C without conflict" "1APA 10CUC" "$(rows)"

   echo "== not taken until the broadcast is over"
   conflict
   driver distribute >/dev/null
   sql "update timers set state = 'F' where id = 1; update timers set evtstarttime = unix_timestamp() - 7200 where id in (1, 10);
        update timersdone set state = 'R' where id = 101; delete from useevents where cnt_useid = 1"
   driver distribute >/dev/null
   is "copy withdrawn" "1AFA 10BDA" "$(rows | cut -d' ' -f1,3)"
   is "done entry untouched" "R C" "$(dones)"

   echo "== second copy after a refused one, old timer deleted by the user"
   conflict
   driver distribute >/dev/null
   sql "update timers set state = 'E', action = 'F' where id = 10"
   driver distribute >/dev/null
   sql "update timers set source = 'webif', action = 'D' where id = 1"
   driver distribute >/dev/null
   is "copy withdrawn" "1APD 2APA 10BEF 11CDA" "$(rows)"
   is "done entry deleted" "D C" "$(dones)"

   echo "== old timer switched off by the user"
   conflict
   driver distribute >/dev/null
   sql "update timers set source = 'webif', active = 0, action = 'M' where id = 1"
   driver distribute >/dev/null
   is "copy withdrawn" "1APM 2APA 10BDA" "$(rows)"
   is "done entry untouched" "C C" "$(dones)"

   echo "== old timer moved by the user while the copy is open"
   conflict
   driver distribute >/dev/null
   timer 20 C 1 Ca 1 101 0 webif
   sql "update timers set source = 'webif', action = 'D' where id = 1"
   driver distribute >/dev/null
   is "copy withdrawn" "1APD 2APA 10BDA 20CPA" "$(rows)"
   is "done entry untouched" "C C" "$(dones)"

   echo "== copy deleted by the user"
   conflict
   driver distribute >/dev/null; take 10
   sql "update timers set source = 'webif', state = 'D' where id = 10"
   driver distribute distribute >/dev/null
   is "not moved again" "1APA 2APA 10BDA" "$(rows)"
   is "done entry untouched" "C C" "$(dones)"

   echo "== copy switched off by the user"
   conflict
   driver distribute >/dev/null; take 10
   sql "update timers set source = 'webif', active = 0 where id = 10"
   driver distribute distribute >/dev/null
   is "not moved again" "1APA 2APA 10BPA" "$(rows)"
   is "done entry untouched" "C C" "$(dones)"

   echo "== copy changed by the user before it was taken, then refused"
   conflict
   driver distribute >/dev/null
   sql "update timers set source = 'webif', state = 'E', action = 'F' where id = 10; update timersdone set state = 'f' where id = 101"
   driver distribute >/dev/null
   is "done entry restored" "C C" "$(dones)"

   echo "== copy changed by the user"
   conflict
   driver distribute >/dev/null; take 10
   sql "update timers set source = 'webif' where id = 10"
   driver distribute >/dev/null
   is "old one is deleted" "1APD 2APA 10BPA" "$(rows)"

   echo "== search timer fixed to the VDR of the old timer"
   conflict
   driver distribute >/dev/null; take 10
   sql "update searchtimers set vdruuid = 'uuidA' where id = 1"
   driver distribute >/dev/null
   is "copy is removed" "1APA 2APA 10BPD" "$(rows)"

   echo "== refused, then a run of the search timers"
   conflict
   event 5 Cz first 600
   sql "update useevents set sub_shorttext = 'done101', sub_compshorttext = 'DONE101', sub_comptitle = 't', sub_title = 'first' where cnt_useid = 5"
   sql "insert into timers (id, vdruuid, eventid, doneid, autotimerid, source, type, state, action, active) values (10, 'uuidB', 1, 101, 1, 'epgd', 'R', 'E', 'F', 1);
        update timersdone set state = 'f' where id = 101; update searchtimers set lastrun = 0, repeatfields = 2"
   driver search >/dev/null
   is "repeat isn't planned" "" "$(byEvent 5)"

   echo "== mail"
   conflict
   is "not reported while the move is fresh" "reported: 0" "$(driver distribute mail | grep reported)"
   sql "update timers set inssp = inssp - 1801, wakeuphours = 72 where id = 10"
   is "reported if B doesn't take it" "reported: 1" "$(driver distribute mail | grep reported)"

   for state in attached detached crashed; do
      echo "== mail, B is $state"
      conflict
      sql "update parameters set value = '1' where name = 'timerWakeupHours'; update vdrs set state = '$state' where uuid = 'uuidB'"
      driver distribute >/dev/null
      sql "update timers set inssp = inssp - 1801 where id = 10"
      is "not reported before the time of the wakeup" "reported: 0" "$(driver distribute mail | grep reported)"
      event 3 Cc third 0; timer 3 A 3 Cc 2 103 0
      is "conflict of other timers reported meanwhile" "reported: 1" "$(driver mail | grep reported)"
      sql "delete from timers where id = 3; update timers set tccmailcnt = null; update timers set wakeuphours = 72 where id = 10"
      is "reported if B doesn't take it after the wakeup" "reported: 1" "$(driver distribute mail | grep reported)"
   done
}

# ------------------------------------------
# planned timers are checked again against their search timer and the done entries

planned() # [vdr of the search timer] [source of the timer]: timer 1 of search timer 1 for event 1
{
   reset 0
   event 1 Ca first 0; search 1 first "${1:-uuidA}"
   timer 1 A 1 Ca 1 101 0 "$2"
   sql "update timersdone set title = 'first', comptitle = 'first', shorttext = 'part1', compshorttext = 'PART1';
        alter table timers auto_increment = 10; alter table timersdone auto_increment = 1000"
}

late()    { sql "update timersdone set shorttext = null, compshorttext = null where id = ${1:-101}"; }     # created without a shorttext
history() # <id> <state> <compshorttext> [compshorttext of table timersdonerules]
{
   sql "insert into timersdone (id, state, source, title, comptitle, shorttext, compshorttext) values ($1, '$2', 'epgd', 'first', 'first', '$3', '$3')"
   [ -z "$4" ] || sql "insert into timersdonerules (doneid, comptitle, compshorttext) values ($1, 'first', '$4')"
}
actions() { sql "select concat(id, action) from timers order by id" | tr '\n' ' ' | sed 's/ $//'; }
done1()   { sql "select concat_ws(' ', state, ifnull(shorttext, '-'), ifnull(compshorttext, '-'), if(ifnull(info, '') = '', 'no info', 'info')) from timersdone where id = 101"; }

stays() # <name>
{
   driver search >"$WORK/$DB_NAME.out"
   is "$1" "1A|C part1 PART1 no info" "$(actions)|$(done1)"
}

goes() # <name>
{
   driver search >"$WORK/$DB_NAME.out"
   is "$1" "1T|J part1 PART1 info" "$(actions)|$(done1)"
   is "... without a message" 0 "$(grep -c "^message" "$WORK/$DB_NAME.out")"
}

recheck()
{
   echo "== search criteria"
   planned; stays "still matching"
   planned; sql "update useevents set sub_title = 'other', sub_comptitle = 'other'"; goes "title"
   planned; sql "update searchtimers set category = '\\'Spielfilm\\''; update useevents set sub_category = 'Serie'"; goes "category"
   planned; sql "update searchtimers set category = '\\'Spielfilm\\''; update useevents set sub_category = 'Spielfilm'"; stays "same category"
   planned; sql "update searchtimers set channelids = 'Cb'"; goes "channel"
   planned; sql "update searchtimers set starttime = 2000"; goes "time"
   planned; sql "update searchtimers set year = '2000-2010'; update useevents set sub_year = '1999'"; goes "year"

   planned; sql "update searchtimers set durationmin = 61"; goes "too short"
   planned; sql "update searchtimers set durationmin = 60, durationmax = 60"; stays "duration at the limits"
   planned; sql "update searchtimers set durationmax = 59"; goes "too long"
   planned; sql "update searchtimers set durationmax = 60; update useevents set cnt_duration = 3659"; stays "only seconds above the maximum"
   planned; sql "update searchtimers set durationmin = 60; update useevents set cnt_duration = 3599"; goes "a second below the minimum"

   echo "== ... of a timer not to be touched"
   planned uuidA webif; sql "update useevents set sub_title = 'other'"; stays "changed by the user"
   planned; sql "update useevents set sub_title = 'other'; update timers set state = 'R'"; stays "recording"
   planned; sql "update searchtimers set active = 0, channelids = 'Cb'"; stays "search timer switched off"
   planned; sql "update searchtimers set state = 'D', channelids = 'Cb'"; stays "search timer deleted"
   planned; sql "update channelmap set unknownatvdr = 1"; stays "channel temporarily unknown at a VDR"
   planned; sql "truncate channelmap"; stays "channelmap just loaded"
   planned; sql "update searchtimers set expression = '(', searchmode = 2"; stays "invalid expression"; expected=$((expected+2))
   planned; sql "update useevents set sub_title = 'other', cnt_starttime = unix_timestamp() + 600;
                 update timers set evtstarttime = unix_timestamp() + 600"; stays "starts in a few minutes"

   echo "== matching again"
   planned; sql "update searchtimers set channelids = 'Cb'"; driver search >/dev/null
   sql "update timers set action = 'A', state = 'D'; update searchtimers set channelids = null"
   driver search >/dev/null
   is "new timer" "1A 10C" "$(actions)"
   planned; sql "update searchtimers set channelids = 'Cb'"; driver search >/dev/null
   sql "update searchtimers set channelids = null"; driver search >/dev/null
   is "... also if the VDR hasn't removed the old one yet" "1T 10C" "$(actions)"
   planned; sql "update timers set action = 'A', state = 'D'; update timersdone set state = 'J'"
   driver search >/dev/null
   is "none if it was deleted otherwise" "1A" "$(actions)"

   echo "== shorttext arrives after the creation"
   planned; late; stays "new episode, shorttext stored at the done entry"
   planned; late; history 50 R PART1; driver search >"$WORK/$DB_NAME.out"
   is "already recorded" "1T|J part1 PART1 info" "$(actions)|$(done1)"
   is "... without a message" 0 "$(grep -c "^message" "$WORK/$DB_NAME.out")"
   sql "update timers set action = 'A', state = 'D'"; driver search >/dev/null
   is "... and not created again" "1A" "$(actions)"
   planned; late; history 50 R X PART1; driver search >/dev/null
   is "already recorded with a text changed by the EPG rules" "1T" "$(actions)"
   planned; late; history 50 F PART1; stays "recording has failed"
   planned uuidA webif; late; history 50 R PART1; stays "changed by the user"
   planned; late; history 50 R PART1; sql "update searchtimers set repeatfields = 0"; driver search >/dev/null
   is "repeats are wanted" "1A|C - - no info" "$(actions)|$(done1)"
   planned; late; history 50 R PART1; sql "update searchtimers set repeatfields = 1; update timersdone set comptitle = 'x' where id = 50"; driver search >/dev/null
   is "only the title is compared" "1A|C - - no info" "$(actions)|$(done1)"

   planned; late; event 2 Cb first 0; timer 2 A 2 Cb 1 102 0; late 102
   sql "update timersdone set title = 'first', comptitle = 'first'; update useevents set sub_shorttext = 'part1', sub_compshorttext = 'PART1'"
   driver search >/dev/null
   is "planned twice, one is left" "1 1" "$(sql "select concat(sum(action = 'A'), ' ', sum(action = 'T')) from timers")"
   is "... with the shorttext" "C part1" "$(sql "select concat(d.state, ' ', d.shorttext) from timersdone d, timers t where t.doneid = d.id and t.action = 'A'")"
   driver search >/dev/null
   is "... also after the next run" "1 1" "$(sql "select concat(sum(action = 'A'), ' ', sum(action = 'T')) from timers")"

   echo "== ... and the other timer of the episode doesn't record it"
   other() # <name> <sql>: timer 2 of the same episode with a shorttext
   {
      planned; late; event 2 Cb first 0; timer 2 A 2 Cb 1 102 0; history 50 F X
      sql "update timersdone set title = 'first', comptitle = 'first', shorttext = 'part1', compshorttext = 'PART1' where id = 102;
           update useevents set sub_shorttext = 'part1', sub_compshorttext = 'PART1'; $2"
      driver search >/dev/null
      is "$1" "A C part1" "$(sql "select concat_ws(' ', t.action, d.state, d.shorttext) from timers t, timersdone d where t.id = 1 and d.id = 101")"
   }
   other "deleted by the user" "update timers set state = 'D' where id = 2; update timersdone set state = 'D' where id = 102"
   other "deletion requested" "update timers set action = 'D' where id = 2"
   other "switched off" "update timers set active = 0 where id = 2"
   other "its done entry is left only" "delete from timers where id = 2"
   other "removed in the same run" "update searchtimers set channelids = 'Ca'"
   planned; late; event 2 Cb first 0; timer 2 B 2 Cb 1 102 0; late 102
   sql "update timersdone set title = 'first', comptitle = 'first'; update useevents set sub_shorttext = 'part1', sub_compshorttext = 'PART1'; update searchtimers set channelids = 'Cb'"
   driver search >/dev/null
   is "... the other way round" "1T 2A" "$(actions)"
   other "only switches the channel" "update timers set type = 'V' where id = 2"
   other "broadcast is over, VDR was off" "update timers set evtstarttime = unix_timestamp() - 259200 where id = 2; update useevents set cnt_starttime = unix_timestamp() - 259200 where cnt_useid = 2"

   echo "== the event is replaced by an other one at the same time"
   planned uuidA webif; late; sql "update useevents set cnt_useid = 7, sub_title = 'other', sub_comptitle = 'other'"; driver search >/dev/null
   is "the entry of the user's timer keeps its texts" "C - - no info" "$(done1)"

   echo "== database error"
   planned; late; history 50 F X; sql "update useevents set sub_episodecomppartname = 'a\\'b'"; stays "check of the history fails"; expected=$((expected+3))

   echo "== done entry shared with an other timer (move in progress)"
   planned; late; timer 2 B 1 Ca 1 102 0; sql "update timers set doneid = 101 where id = 2; delete from timersdone where id = 102"
   history 50 R PART1; driver search >/dev/null
   is "waits until the move is finished" "1A 2A|C - - no info" "$(actions)|$(done1)"
   sql "delete from timers where id = 2"; driver search >/dev/null
   is "... then it's removed" "1T|J part1 PART1 info" "$(actions)|$(done1)"
   planned; timer 2 B 1 Ca 1 102 0 webif; sql "update timers set doneid = 101 where id = 2; delete from timersdone where id = 102; update searchtimers set channelids = 'Cb'"
   driver search >/dev/null
   is "the entry stays for the timer of the user" "C part1 PART1 no info" "$(done1)"

   echo "== long name with umlauts"
   planned; sql "update searchtimers set channelids = 'Cb', name = concat('x', repeat('ü', 99))"; goes "reason is stored"; expected=$((expected+1))   # the name is cut within a character

   echo "== shorttext has changed"
   planned; history 50 R PART2; sql "update useevents set sub_shorttext = 'part2', sub_compshorttext = 'PART2'"
   stays "already recorded, but may be a general text"
}

# ------------------------------------------
# the DVB event of a timer got an other id by the merge with an external event

merged() # <new id> <moved by minutes> [flag]: the DVB event 1
{
   sql "update useevents set cnt_source = 'vdr', cnt_updflg = '${3:-L}', cnt_useid = $1, cnt_starttime = cnt_starttime + $2*60 where cnt_masterid = 1"
}

assigned() { sql "select concat_ws(' ', eventid, state, action, evtstarttime = $DAY + $1*60) from timers where id = 1"; }

former()
{
   echo "== event got an other id by the merge"
   planned; merged 900 0; driver search >/dev/null
   is "same start time" "900 P A 1" "$(assigned 0)"
   planned; merged 900 40; driver search >"$WORK/$DB_NAME.out"
   is "moved by 40 minutes" "900 u J" "$(sql "select concat_ws(' ', eventid, state, action) from timers where id = 1")"
   is "... the done entry stays" C "$(sql "select state from timersdone where id = 101")"
   is "... no other timer" 1 "$(sql "select count(*) from timers")"
   is "... start time is reported" 1 "$(grep -c "Starttime of event (900)" "$WORK/$DB_NAME.out")"
   planned uuidA webif; merged 900 40; sql "update timers set autotimerid = null"; driver search >/dev/null
   is "manual timer" "900 u J" "$(sql "select concat_ws(' ', eventid, state, action) from timers where id = 1")"
   planned; merged 900 40; event 2 Ca first 0; driver search >/dev/null
   is "an other event at the former time" "900" "$(sql "select eventid from timers where id = 1")"
   planned; merged 900 40 D; driver search >/dev/null
   is "merged, but cancelled" "1T" "$(actions)"
   planned; merged 900 40; sql "update useevents set cnt_channelid = 'Cz'"; driver search >/dev/null
   is "same id at an other channel" "1T" "$(sql "select concat(id, action) from timers where id = 1")"

   echo "== search fields"
   hits() # <name> <expected> <expression> <mode> <fields>
   {
      reset; search 1 x uuidA; event 1 Ca first 0
      sql "update useevents set sub_longdescription = 'Film mit Bud Spencer, Teil 2', sub_complongdescription = 'FILMMITBUDSPENCERTEIL2', sub_actor = 'Terence Hill, Margit Müller';
           update searchtimers set expression = '$3', searchmode = $4, searchfields = $5"
      driver search >/dev/null
      is "$1" "$2" "$(sql "select count(*) from timers")"
   }
   hits "description with blanks" 1 "Bud Spencer" 4 4
   hits "description, regular expression" 1 "(Bud.?Spencer)" 2 4
   hits "actor" 1 "Terence Hill" 4 8
   hits "actor with umlaut" 1 "müller" 4 8
   hits "actor isn't searched in the description" 0 "Terence Hill" 4 7
   hits "description isn't searched for the actor" 0 "Bud Spencer" 4 8
}

# ------------------------------------------
# timers of the web frontend, needs a config directory of a test epghttpd (CONF) for the database

web()
{
   if [ -z "$CONF" ]; then
      echo "== web frontend skipped, CONF isn't set"
      return
   fi

   confValue() { sed -n "s/^ *$1 *= *//p" "$CONF/epgd.conf" | tail -1; }

   if [ "$(confValue DbPort)" != "$DB_PORT" ] || [ "$(confValue DbName)" != "$DB_NAME" ] || [ "$(confValue HttpPort)" = 9999 ]; then
      echo "refusing to run: '$CONF/epgd.conf' isn't the config of the test database '$DB_NAME'"
      exit 2
   fi

   local ip=$(ip -4 -o addr show "$(confValue HttpDevice)" | awk '{ sub("/.*", "", $4); print $4; exit }')
   local url="http://$ip:$(confValue HttpPort)/data"

   save() { curl -s -H 'Content-Type: application/json' -d "$1" "$url/save-timer" >>"$WORK/$DB_NAME-web.log"; }

   reset
   ./epghttpd -n -t -c "$CONF" -l 7 -i "$WORK/pid-$DB_NAME" >"$WORK/$DB_NAME-httpd.log" 2>&1 </dev/null &
   local httpd=$!
   for i in $(seq 1 60); do curl -s -o /dev/null "$url/vdrs" && break; sleep 0.5; done

   echo "== web frontend"
   event 1 Ca first 0; event 9 Cb hand 0; timer 100 A 9 Cb 0 100 0 webif
   save '{"eventid":1,"vdruuid":"any","type":"R","active":1}'
   is "new timer" "uuidB webif C" "$(sql "select concat_ws(' ', vdruuid, source, action) from timers where eventid = 1")"
   local id=$(sql "select id from timers where eventid = 1")
   save "{\"id\":100,\"eventid\":9,\"vdruuid\":\"uuidA\",\"type\":\"R\",\"active\":1}"
   is "saved again at A" "uuidA" "$(byEvent 9)"
   timer 500 B 9 Cb 0 100 0; sql "update timers set action = 'C', state = 'U' where id = 500"
   curl -s -H 'Content-Type: application/json' -d '{"delete":[100],"deletedone":1}' "$url/save-timer" >/dev/null
   is "deleted with its done entry, the copy too" "100D 500A" "$(sql "select concat(id, action) from timers where id in (100, 500) order by id" | tr '\n' ' ' | sed 's/ $//')"
   sql "delete from timers where id in (100, 500)"; timer 100 A 9 Cb 0 100 0 webif
   event 2 Ca switch 0
   save '{"eventid":2,"vdruuid":"any","type":"V","active":1}'
   is "switch timer stays 'any'" any "$(byEvent 2)"
   save '{"channelid":"Ca","vdruuid":"any","type":"R","active":1,"weekdays":3,"starttime":1200,"endtime":1300,"file":"weekly"}'
   is "weekly timer without day stays 'any'" any "$(sql "select vdruuid from timers where weekdays = 3")"
   save "{\"channelid\":\"Ca\",\"vdruuid\":\"any\",\"type\":\"R\",\"active\":1,\"day\":$DAY,\"starttime\":1200,\"endtime\":1300,\"file\":\"byday\"}"
   is "timer without event" uuidB "$(sql "select vdruuid from timers where eventid is null and day > 0 and id > 100")"
   sql "update parameters set value = '0' where name = 'timerDistribution'"
   event 3 Ca third 200
   save '{"eventid":3,"vdruuid":"any","type":"R","active":1}'
   is "switched off" any "$(byEvent 3)"

   kill $httpd; wait $httpd 2>/dev/null
}

: >"$WORK/$DB_NAME.log"
for g in ${*:-create move recheck former web}; do $g; done

errors=$(grep -ciE "sql-error|errors? in" "$WORK/$DB_NAME.log")
is "no unexpected database error" "$expected" "$errors"

is "each run has finished" "$(grep -c "^start$" "$WORK/$DB_NAME.log")" "$(grep -c "^done$" "$WORK/$DB_NAME.log")"

echo "$passed passed, $failed failed"
[ $failed = 0 ]
