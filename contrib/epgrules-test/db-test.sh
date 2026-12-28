#!/bin/bash
#
# test of the EPG rules against a TEST database (call from the source root after 'make')
#
#   it replaces the content of the databases, never use a real one. The groups run at the same time,
#   each with an own database <DB_NAME>_<group>, which are created if missing. The functions epglv and epglvr
#   (mariadb-plugin-epglv) have to be installed at the server
#
#   db-test.sh [store|reapply|failure|history|dvb|cleanup ...]      default all
#

DB_HOST=${DB_HOST:-127.0.0.1}
DB_PORT=${DB_PORT:-33077}
DB_NAME=${DB_NAME:-rules}
DB_USER=${DB_USER:-epg2vdr}
DB_PASS=${DB_PASS:-epg}
WORK=${WORK:-${TMPDIR:-/usr/local/src/user/CLAUDE_TMP}/epgrules-db-test}

if [ "$DB_PORT" = 3306 ] || [ "$DB_NAME" = epg2vdr ]; then
   echo "refusing to run: this looks like the production database"
   exit 2
fi

GROUPS_ALL="store reapply failure history dvb cleanup"

# without a group (internal: GROUP) build the driver and start all groups

if [ -z "$GROUP" ]; then
   mkdir -p "$WORK"

   g++ -std=c++17 -ggdb -w $(mariadb_config --cflags) $(python3-config --includes) $(xml2-config --cflags) -D_GNU_SOURCE -D__STDC_FORMAT_MACROS \
       -DUSEUUID -DUSEMD5 -DUSELIBXML -DUSELIBARCHIVE -DUSEJSON -DUSEGUNZIP -DSYSDWDIFO -DUSESYSD -DBINDEST='""' -DPLGDIR='"/nonexistent"' -DTARGET='"epgd"' \
       -I. contrib/epgrules-test/driver.cc $(ls obj/*.o scraper/*/*.o lib/fuzzy.o | grep -vE '^(obj/)?(main|httpd|web.*|eptest)\.o$') -o "$WORK/driver" \
       -rdynamic -L./lib -lhorchi $(python3-config --embed --ldflags --libs) -lrt -lz -larchive -ldl -lcrypto -luuid -lpcre2-8 $(mariadb_config --libs_r) \
       -ljansson -lcurl -lxml2 -lxslt -lexslt $(pkg-config --libs libsystemd) || exit 2

   for group in ${*:-$GROUPS_ALL}; do
      mariadb --no-defaults -h"$DB_HOST" -P"$DB_PORT" -u"$DB_USER" -p"$DB_PASS" \
         -e "create database if not exists ${DB_NAME}_$group character set utf8mb3 collate utf8mb3_general_ci" || exit 2
      GROUP=$group DRIVER="$WORK/driver" DB_NAME="${DB_NAME}_$group" WORK="$WORK/$group" "$0" >"$WORK/$group.out" 2>&1 &
      pids="$pids $!"
   done

   state=0
   for pid in $pids; do wait "$pid" || state=1; done
   for group in ${*:-$GROUPS_ALL}; do cat "$WORK/$group.out"; done
   exit $state
fi

mkdir -p "$WORK/conf" "$WORK/cache"
cp configs/epg.dat configs/recording.py configs/*.sql "$WORK/conf/"
cat >"$WORK/conf/channelmap.conf" <<EOF
sngtv:1:1 = Ca // Ca
sngtv:2:1 = Cb // Cb
xmltv:3:1 = Cx // Cx
vdr:000:0 = Cv // Cv
EOF
cat >"$WORK/conf/epgd.conf" <<EOF
DbHost = $DB_HOST
DbPort = $DB_PORT
DbName = $DB_NAME
DbUser = $DB_USER
DbPass = $DB_PASS
EpgView = eventsview.sql
EpgViewWeb = eventsviewplain.sql
TheTvDBView = thetvdbview.sql
CachePath = $WORK/cache
SeriesEnabled = 0
scrapEpg = 0
scrapRecordings = 0
EOF

sql()    { mariadb --no-defaults -N -B -h"$DB_HOST" -P"$DB_PORT" -u"$DB_USER" -p"$DB_PASS" "$DB_NAME" -e "$1"; }
driver() { echo "== $*" >>"$WORK/log"; LANG=de_DE.UTF-8 "$DRIVER" "$WORK/conf" "$@" 2>&1 | tee -a "$WORK/log"; }

passed=0
failed=0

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

DAY=$(date -d "2 days 12:00" +%s)

reset()
{
   sql "set foreign_key_checks = 0; truncate events; truncate useevents; truncate timers; truncate timersdone; truncate searchtimers;
        truncate vdrs; delete from parameters where name not like '%.md5'; truncate messages; truncate epgrules; truncate components; truncate timersdonerules;"
}

changed=0

rule() # <pos> <field> <pattern> <substitute> [replacement] [condition field] [condition pattern] [sources]
{
   changed=$((changed+1))
   sql "insert into epgrules (pos, active, name, sources, field, pattern, substitute, replacement, condfield, condpattern)
           values ($1, 1, 'rule$1', '${8:-extern}', '$2', '$3', $4, '$5', nullif('$6', ''), nullif('$7', ''));"
   release
}

release()
{
   changed=$((changed+1))
   sql "replace into parameters (owner, name, value) values ('epgd', 'epgRulesVersion', $((1000 + changed)))"
}

number() { rule ${1:-1} title '\\s*\\(\\d+(\\/\\d+)?\\)\\s*\$' 1 '' shorttext '.+'; }

xml() # <title> <shorttext> <description> [offset in minutes]
{
   printf '<title>%s</title>' "$1"
   [ -n "$2" ] && printf '<shorttext>%s</shorttext>' "$2"
   [ -n "$3" ] && printf '<longdescription>%s</longdescription>' "$3"
   printf '<starttime>%s</starttime><duration>3600</duration>' $((DAY + ${4:-0}*60))
}

row() { sql "select $2 from events where eventid = $1"; }

sums() { sql "select md5(group_concat(concat_ws('|', eventid, channelid, ifnull(title,'-'), ifnull(shorttext,'-'), ifnull(longdescription,'-'), ifnull(comptitle,'-'),
                 ifnull(compshorttext,'-'), ifnull(complongdescription,'-')) order by eventid, channelid)) from events ${1:+where $1}"; }

# ------------------------------------------
# old fileref entries

fileref() # <name> <source> <days since the last change> [tag]
{
   sql "insert into fileref set name = '$1', source = '$2', extid = '1', fileref = '$1-x', tag = '${4:-x}', inssp = 1, updsp = unix_timestamp() - $3 * 86400 - 60"
}

event() # <eventid> <source> <fileref> <start, days from now>
{
   sql "insert into events set masterid = $1, useid = $1, eventid = $1, source = '$2', channelid = 'Ca', fileref = '$3-x', updflg = 'A', title = 'test',
           starttime = unix_timestamp() + $4 * 86400, duration = 3600, inssp = 1, updsp = 1"
}

cleanup()
{
   local past=$(date -d "3 days ago" +%Y%m%d) next=$(date -d "5 days" +%Y%m%d)

   reset; sql "truncate fileref"

   fileref 1-$past sngtv 3;           event 1 sngtv 1-$past -3        # the event is removed by the same clean-up
   fileref 1-$next sngtv 10;          event 2 sngtv 1-$next 5
   fileref 2-$next sngtv 1                                            # no events, but new
   fileref 3-$next sngtv 3;           event 3 xmltv 3-$next 5         # used by an other source only
   fileref xml-$past xmltv 3
   fileref __FILE__-xmltv-$past xmltv 3
   fileref ${past}_de_qy.zip epgdata 0
   fileref ${next}_de_qy.zip epgdata 3

   driver cleanup

   echo "== entries of all sources without events are removed"
   is "remaining" "1-$next 2-$next ${next}_de_qy.zip" "$(sql "select group_concat(name order by name separator ' ') from fileref")"
   is "events" "2 3" "$(sql "select group_concat(eventid order by eventid separator ' ') from events")"
}

# ------------------------------------------
# events stored by a plugin

store()
{
   echo "== without rules"
   reset
   driver parse sngtv Ca 1 "$(xml 'Panda &amp; Co. (358)' 'Folge 358' 'Text')"
   is "title" "Panda & Co. (358)" "$(row 1 title)"
   is "nothing marked" "NULL NULL NULL NULL" "$(row 1 "concat_ws(' ', ifnull(ruleflg,'NULL'), ifnull(origtitle,'NULL'), ifnull(origshorttext,'NULL'), ifnull(origlongdescription,'NULL'))")"
   is "comp" "PANDACO358 FOLGE358" "$(row 1 "concat(comptitle, ' ', compshorttext)" | sed 's/ 358$/ FOLGE358/')"

   echo "== corrected"
   reset; number
   driver parse sngtv Ca 1 "$(xml 'Panda &amp; Co. (358)' 'Folge 358' 'Text')"
   is "title" "Panda & Co." "$(row 1 title)"
   is "original" "1 Panda & Co. (358)" "$(row 1 "concat(ruleflg, ' ', origtitle)")"
   is "comptitle" PANDACO "$(row 1 comptitle)"
   is "others without original" "NULL NULL" "$(row 1 "concat(ifnull(origshorttext,'NULL'), ' ', ifnull(origlongdescription,'NULL'))")"

   echo "== same event twice"
   before=$(sums)
   driver parse sngtv Ca 1 "$(xml 'Panda &amp; Co. (358)' 'Folge 358' 'Text')"
   is "same data" "$before" "$(sums)"
   is "original" "1 Panda & Co. (358)" "$(row 1 "concat(ruleflg, ' ', origtitle)")"

   echo "== title changed by the provider, no number anymore"
   driver parse sngtv Ca 1 "$(xml 'Neu' 'Folge 358' 'Text')"
   is "title" Neu "$(row 1 title)"
   is "not marked" "NULL NULL" "$(row 1 "concat(ifnull(ruleflg,'NULL'), ' ', ifnull(origtitle,'NULL'))")"

   echo "== provider doesn't deliver the shorttext anymore"
   reset; rule 1 shorttext '^' 1 'X '
   driver parse sngtv Ca 1 "$(xml Titel Unter Text)"
   is "first" "X Unter" "$(row 1 shorttext)"
   driver parse sngtv Ca 1 "$(xml Titel '' Text)"
   is "applied to the original" "X Unter" "$(row 1 shorttext)"
   is "original" Unter "$(row 1 origshorttext)"

   echo "== shorttext emptied"
   reset; rule 1 shorttext '.*' 1 ''
   driver parse sngtv Ca 1 "$(xml Titel Unter Text)"
   is "NULL" "NULL NULL Unter 2" "$(row 1 "concat_ws(' ', ifnull(shorttext,'NULL'), ifnull(compshorttext,'NULL'), origshorttext, ruleflg)")"

   echo "== moved from the title to the shorttext, umlauts"
   reset; rule 1 title '^(?<title>Tatort): (?<shorttext>.*)\$' 0
   driver parse sngtv Ca 1 "$(xml 'Tatort: Über Bord' '' Text)"
   is "fields" "Tatort|Über Bord|3|Tatort: Über Bord|NULL" "$(row 1 "concat_ws('|', title, shorttext, ruleflg, origtitle, ifnull(origshorttext,'NULL'))")"

   echo "== genre, country, year, contents"
   reset; rule 1 shorttext '^(?<genre>[^,]+), (?<country>[^ ]+) (?<year>[0-9]+)(?<content:16>)\$' 0
   driver parse sngtv Ca 1 "$(xml Titel 'Krimi, Deutschland 2024' '')"
   is "fields" "Krimi|Deutschland|2024|0x10,|NULL" "$(row 1 "concat_ws('|', genre, country, year, contents, ifnull(ruleflg,'NULL'))")"

   echo "== broken rule"
   reset; rule 1 title '(abc' 1 ''; number 2
   out=$(driver parse sngtv Ca 1 "$(xml 'Panda (358)' Folge '')")
   is "stored, other rules work" Panda "$(row 1 title)"
   is "one warning" 1 "$(echo "$out" | grep -c "Ignoring EPG rule 'rule1'")"

   echo "== rules without the flag u keep the characters complete"
   reset; rule 1 title '[–„“]' 1 ''; sql "update epgrules set flags = 'g'"; rule 2 title 'Sendung' 1 Serie
   driver parse sngtv Ca 1 "$(xml 'Neue „kleine“ … Sendung' Unter Text)" >/dev/null
   is "stored, other rules work" "Neue „kleine“ … Serie" "$(row 1 title)"

   echo "== text too long for the other field"
   reset; rule 1 description '^(?<shorttext>.+)\$' 0
   driver parse sngtv Ca 1 "$(xml Titel Unter "$(printf 'a%.0s' {1..299})ähnlich")" >/dev/null
   is "cut between two characters" "299 299" "$(row 1 "concat(char_length(shorttext), ' ', length(shorttext))")"

   echo "== source"
   reset; rule 1 title '^' 1 'X ' '' '' xmltv
   driver parse sngtv Ca 1 "$(xml A '' '')" xmltv Cx 2 "$(xml A '' '')"
   is "only xmltv" "A X A" "$(row 1 title) $(row 2 title)"
}

# ------------------------------------------
# changed rules for loaded events

reapply()
{
   echo "== rule added, changed and removed"
   reset
   driver parse sngtv Ca 1 "$(xml 'Panda (358)' 'Folge 358' 'Text')" sngtv Ca 2 "$(xml 'Tatort: Über Bord' '' '' 60)" sngtv Cb 3 "$(xml 'Ohne' 'Unter' 'Text')"
   sql "insert into events (eventid, channelid, source, updflg, version, tableid, useid, title, comptitle, shorttext, compshorttext, starttime, duration)
           values (9, 'Cv', 'vdr', 'P', 1, 78, 0, 'Panda (358)', 'PANDA358', 'Folge 358', '358', $DAY, 3600);
        insert into events (eventid, channelid, source, updflg, version, tableid, useid, title, comptitle, shorttext, compshorttext, starttime, duration)
           values (8, 'Ca', 'sngtv', 'A', 1, 78, 0, 'Panda (357)', 'PANDA357', 'Folge 357', '357', unix_timestamp() - 9000, 3600);
        update events set updsp = 1000"
   org=$(sums); orgvdr=$(sums "source = 'vdr'")

   number 1; rule 2 title '^(?<title>Tatort): (?<shorttext>.*)\$' 0; rule 3 longdescription x 1 y; rule 4 description '^' 1 'Originaltitel: '
   is "changed" "changed: 3" "$(driver check | grep changed)"
   is "number" "Panda PANDA" "$(row 1 "concat(title, ' ', comptitle)")"
   is "groups" "Tatort Über Bord" "$(row 2 "concat(title, ' ', shorttext)")"
   is "useevents" Panda "$(sql "select sub_title from useevents where sub_eventid = 1")"
   is "DVB untouched" "$orgvdr" "$(sums "source = 'vdr'")"
   is "past event untouched" "Panda (357)" "$(row 8 title)"
   is "applied" 1 "$(sql "select count(*) from parameters a, parameters b where a.name = 'epgRulesVersion' and b.name = 'epgRulesApplied' and a.value = b.value")"

   sql "update events set updsp = 1000"
   is "nothing to do" "changed: 0" "$(driver check | grep changed)"
   release
   is "applied twice changes nothing" "changed: 0" "$(driver check | grep changed)"
   is "updsp kept" 0 "$(sql "select count(*) from events where updsp != 1000")"
   is "prefix only once" "Originaltitel: Text" "$(row 1 longdescription)"

   sql "delete from epgrules"; release
   is "removed" "changed: 3" "$(driver check | grep changed)"
   is "all data as before" "$org" "$(sums)"
   is "nothing marked" 0 "$(sql "select count(*) from events where ruleflg is not null or origtitle is not null or origshorttext is not null or origlongdescription is not null")"
   is "useevents as before" "Panda (358)" "$(sql "select sub_title from useevents where sub_eventid = 1")"

   echo "== rules stored while an import is running or epgd was stopped"
   number
   is "before the next import" "changed: 1" "$(driver update | grep changed)"

   echo "== episode reference of the old title"
   reset
   driver parse sngtv Ca 1 "$(xml 'Panda (358)' 'Folge 358' '')" sngtv Ca 2 "$(xml 'Andere' 'Folge' '' 60)"
   sql "update events set episodecompname = 'E', episodecompshortname = 'E', episodecomppartname = 'E', episodelang = 'de'"
   number; driver check >/dev/null
   is "reset only for the changed one" "NULL E" "$(row 1 "ifnull(episodecompname, 'NULL')") $(row 2 episodecompname)"

   echo "== planned timer and its repeat"
   reset
   driver parse sngtv Ca 1 "$(xml 'Panda (358)' 'Folge 358' '')" sngtv Cb 2 "$(xml 'Panda (358)' 'Folge 358' '' 600)"
   sql "update events set useid = masterid"
   master=$(row 1 masterid)
   sql "insert into vdrs (uuid, name, state, shareinweb, svdrp, mac) values ('uuidA', 'A', 'attached', 1, 0, '00:00:00:00:00:00');
        insert into searchtimers (id, name, active, expression, searchmode, searchfields, repeatfields, state, vdruuid, type, namingmode, modsp, lastrun)
           values (1, 'Panda', 1, 'Panda', 2, 1, 3, '', 'uuidA', 'R', 0, unix_timestamp(), 0);
        insert into timersdone (id, state, source, title, comptitle, shorttext, compshorttext, autotimerid, timerid, starttime)
           values (10, 'C', 'epgd', 'Panda (358)', 'PANDA358', 'Folge 358', 'FOLGE358', 1, 100, $DAY),
                  (11, 'R', 'epgd', 'Panda (1)', 'PANDA1', 'Folge 1', 'FOLGE1', 1, 99, $DAY);
        insert into timers (id, vdruuid, eventid, channelid, evtstarttime, source, type, state, action, active, day, starttime, endtime, file, autotimerid, doneid, weekdays, inssp)
           values (100, 'uuidA', $master, 'Ca', $DAY, 'epgd', 'R', 'P', 'A', 1, unix_timestamp(from_unixtime($DAY, '%Y-%m-%d')), 1155, 1310, 'Panda', 1, 10, 0, unix_timestamp())"
   number; driver check >/dev/null
   is "planned entry" "C PANDA Panda (358)" "$(sql "select concat_ws(' ', state, comptitle, title) from timersdone where id = 10")"
   is "recorded entry untouched" "R PANDA1" "$(sql "select concat_ws(' ', state, comptitle) from timersdone where id = 11")"
   is "search timer was running" 1 "$(sql "select lastrun > 0 from searchtimers")"
   is "no second timer for the repeat" "100" "$(sql "select group_concat(id) from timers")"
   is "no other done entries" 2 "$(sql "select count(*) from timersdone")"

   echo "== own procedure of the user changes the compare fields with the merge"
   sql "update timersdone set comptitle = 'OLD', compshorttext = 'OLD' where id = 10; update parameters set value = 0 where name = 'epgRulesApplied';
        update events set title = 'Panda (358)', origtitle = null, ruleflg = null"
   sed -i "s/^DECLARE lastrun INT;/&\nupdate events set compshorttext = concat('X', shorttext) where source = 'sngtv';/" "$WORK/conf/mergeepg.sql"
   driver check >/dev/null
   is "done entry like the useevents" "$(sql "select concat_ws(' ', sub_comptitle, sub_compshorttext) from useevents where cnt_channelid = 'Ca'")" \
      "$(sql "select concat_ws(' ', comptitle, compshorttext) from timersdone where id = 10")"
   is "no second timer for the repeat" "100" "$(sql "select group_concat(id) from timers")"

   echo "== stopped after a part of the events, continued later"
   sql "update timersdone set comptitle = 'PANDA358', compshorttext = 'FOLGE358' where id = 10; update parameters set value = 0 where name in ('epgRulesApplied', 'epgRulesDonesSince');
        update events set title = 'Panda (358)', comptitle = 'PANDA358', origtitle = null, ruleflg = null"
   sql "insert into events (eventid, channelid, source, updflg, version, tableid, useid, title, comptitle, starttime, duration)
           select 1000 + seq, 'Cx', 'xmltv', 'A', 1, 78, 0, 'Serie (1)', 'SERIE1', $DAY + 86400 + seq * 60, 3600 from seq_1_to_600;
        update events set shorttext = 'x' where eventid > 1000;
        delimiter //
        create trigger stop_test before update on events for each row begin if old.eventid = 1010 then signal sqlstate '45000' set message_text = 'stopped'; end if; end//"
   driver check >/dev/null
   is "stopped after the first part" "0" "$(sql "select value from parameters where name = 'epgRulesApplied'")"
   is "first part stored" yes "$(sql "select if(count(*) between 1 and 600, 'yes', 'no') from events where ruleflg = 1")"
   sql "drop trigger stop_test"
   driver check >/dev/null
   is "done entry" PANDA "$(sql "select comptitle from timersdone where id = 10")"
   is "no second timer for the repeat" "100" "$(sql "select group_concat(id) from timers")"

   echo "== planned timer deleted by the user"
   sql "delete from events where eventid > 1000; update timers set state = 'D' where id = 100; update timersdone set state = 'D', comptitle = 'PANDA358' where id = 10;
        update parameters set value = 0 where name = 'epgRulesApplied'; update events set title = 'Panda (358)', comptitle = 'PANDA358', origtitle = null, ruleflg = null"
   driver check >/dev/null
   is "not planned again" "D PANDA 100" "$(sql "select concat_ws(' ', state, comptitle, (select group_concat(id) from timers)) from timersdone where id = 10")"
   sql "update timers set state = 'P' where id = 100"

   # the same without the done entry, to be sure that the search timer finds the repeat

   sql "delete from timersdone where id = 10; update parameters set value = 0 where name = 'epgRulesApplied';
        update events set title = 'Panda (358)', origtitle = null, ruleflg = null"
   driver check >/dev/null
   is "a timer for the repeat without done entry" 2 "$(sql "select count(*) from timers")"

   echo "== rule stored right before a run of the search timers"
   sql "delete from epgrules; delete from timers; delete from timersdone; delete from timersdonerules;
        update events set title = 'Panda (358)', comptitle = 'PANDA358', origtitle = null, ruleflg = null; update searchtimers set lastrun = 0;
        insert into timersdone (id, state, source, title, comptitle, shorttext, compshorttext, starttime)
           values (20, 'R', 'epgd', 'Panda', 'PANDA', 'Folge 358', 'XFolge 358', $DAY)"
   number; driver search >/dev/null
   is "rule is applied" "Panda" "$(row 1 title)"
   is "no timer for the recorded episode" 0 "$(sql "select count(*) from timers")"

   # the same without the done entry, to be sure that the search timer finds the episode

   sql "delete from timersdone"; driver search >/dev/null
   is "a timer without the recorded episode" 1 "$(sql "select count(*) from timers")"
}

# ------------------------------------------
# recorded episodes with the title of the provider

history()
{
   reset
   sql "insert into vdrs (uuid, name, state, shareinweb, svdrp, mac) values ('uuidA', 'A', 'attached', 1, 0, '00:00:00:00:00:00');
        insert into searchtimers (id, name, active, expression, searchmode, searchfields, repeatfields, state, vdruuid, type, namingmode, modsp, lastrun)
           values (1, 'Panda', 1, 'Panda', 2, 1, 3, '', 'uuidA', 'R', 0, unix_timestamp(), 0);
        insert into timersdone (id, state, source, title, comptitle, shorttext, compshorttext, autotimerid, channelid, starttime, updsp)
           values (10, 'R', 'epgd', 'Panda (358)', 'PANDA358', 'Folge 358', 'FOLGE358', 1, 'Ca', $DAY - 9000000, 1000),
                  (11, 'F', 'epgd', 'Panda (359)', 'PANDA359', 'Folge 359', 'FOLGE359', 1, 'Ca', $DAY - 9000000, 1000),
                  (12, 'R', 'epgd', 'Andere', 'ANDERE', 'Folge', 'FOLGE', 1, 'Ca', $DAY - 9000000, 1000),
                  (13, 'R', 'epgd', 'Film (2)', 'FILM2', null, null, 1, 'Ca', $DAY - 9000000, 1000)"
   before=$(sql "checksum table timersdone")
   driver parse sngtv Ca 1 "$(xml 'Panda (358)' 'Folge 358' '')" sngtv Cb 2 "$(xml 'Panda (359)' 'Folge 359' '' 600)" >/dev/null
   sql "update events set useid = masterid"

   is "index to compare the texts" "comptitle,compshorttext" "$(sql "select group_concat(column_name order by seq_in_index) from information_schema.statistics
      where table_schema = database() and table_name = 'timersdonerules' and index_name = 'idxcheckdoubles'")"

   echo "== recorded episode and its repeat"
   number; driver check >/dev/null
   is "corrected texts" "10 PANDA FOLGE358,11 PANDA FOLGE359" "$(sql "select group_concat(concat_ws(' ', doneid, comptitle, compshorttext) order by doneid) from timersdonerules")"
   is "history untouched" "$before" "$(sql "delete from timersdone where id > 13; checksum table timersdone")"
   is "only the failed one is recorded again" "$(row 2 masterid)" "$(sql "select group_concat(eventid) from timers")"

   echo "== DVB event with the number"
   sql "truncate timers; insert into useevents select * from useevents where 1 = 0;
        update useevents set sub_title = 'Panda (358)', sub_comptitle = 'PANDA358' where sub_eventid = 1; delete from useevents where sub_eventid = 2"
   driver search >/dev/null
   is "still found by the own title" "" "$(sql "select id from timers")"

   echo "== recorded later, with the title of the DVB"
   sql "insert into timersdone (id, state, source, title, comptitle, shorttext, compshorttext, autotimerid, channelid, starttime, updsp)
           values (20, 'R', 'epgd', 'Panda (360)', 'PANDA360', 'Folge 360', 'FOLGE360', 1, 'Cv', $DAY - 9000, 1000)"
   driver search >/dev/null
   is "added" "PANDA FOLGE360" "$(sql "select concat_ws(' ', comptitle, compshorttext) from timersdonerules where doneid = 20")"

   echo "== done entry committed late, with a lower id"
   sql "delete from timersdonerules where doneid = 11"
   driver_late="insert into timersdone (id, state, title, comptitle, shorttext, compshorttext, channelid, starttime, updsp)
           values (15, 'R', 'Panda (361)', 'PANDA361', 'Folge 361', 'FOLGE361', 'Cv', $DAY - 9000, 1000)"
   driver late "$driver_late" >/dev/null
   is "added" "PANDA FOLGE361" "$(sql "select concat_ws(' ', comptitle, compshorttext) from timersdonerules where doneid = 15")"
   sql "delete from timersdone where id = 15"

   echo "== error while storing the texts"
   sql "update epgrules set replacement = ' X'; create trigger norule before insert on timersdonerules for each row signal sqlstate '45000'"
   release; driver check >/dev/null
   is "events not changed yet" "Panda" "$(row 1 title)"
   sql "drop trigger norule"; driver check >/dev/null
   is "retried completely" "Panda X" "$(row 1 title)"
   is "merge done" "Panda X" "$(sql "select sub_title from useevents where sub_eventid = $(row 1 masterid) limit 1")"
   sql "update epgrules set replacement = ''"; release; driver check >/dev/null

   echo "== rule for a single source, channel and without any"
   sql "update epgrules set sources = 'xmltv'"; release; driver check >/dev/null
   is "source isn't known by the history" 3 "$(sql "select count(*) from timersdonerules")"
   sql "update epgrules set channels = 'Cv'"; release; driver check >/dev/null
   is "channel" 20 "$(sql "select group_concat(doneid) from timersdonerules")"
   sql "delete from epgrules"; release; driver check >/dev/null
   is "rules removed" 0 "$(sql "select count(*) from timersdonerules")"
}

# ------------------------------------------
# events of the broadcaster, stored by the VDR plugin epg2vdr

dvb()
{
   reset
   driver parse sngtv Ca 1 "$(xml 'Panda (358)' 'Folge 358' 'Text')"
   sql "insert into events (eventid, channelid, source, updflg, version, tableid, useid, masterid, title, comptitle, shorttext, compshorttext, starttime, duration)
           values (9, 'Cv', 'vdr', 'P', 1, 78, 9, 9, 'Panda (358)', 'PANDA358', 'Folge 358', 'FOLGE358', $DAY, 3600),
                  (10, 'Cv', 'vdr', 'P', 1, 78, 10, 10, 'Panda (359)', 'PANDA359', 'Folge 359', 'FOLGE359', $DAY + 3600, 3600);
        update events set updsp = 1000"
   org=$(sums)
   sql "insert into timersdone (id, state, source, title, comptitle, shorttext, compshorttext, timerid, starttime)
           values (10, 'C', 'epgd', 'Panda (358)', 'PANDA358', 'Folge 358', 'FOLGE358', 100, $DAY);
        insert into timers (id, vdruuid, eventid, channelid, evtstarttime, source, type, state, action, active, day, starttime, endtime, file, doneid, weekdays, inssp)
           values (100, 'uuidA', 9, 'Cv', $DAY, 'epgd', 'R', 'P', 'A', 1, unix_timestamp(from_unixtime($DAY, '%Y-%m-%d')), 1155, 1310, 'Panda', 10, 0, unix_timestamp())"

   echo "== rule for DVB only"
   rule 1 title '\\s*\\(\\d+\\)\$' 1 '' '' '' vdr
   is "changed" "changed: 2" "$(driver check | grep changed)"
   is "DVB, external event untouched" "Panda (358),Panda,Panda" "$(sql "select group_concat(title order by eventid) from events")"
   is "original" "1 Panda (358) PANDA" "$(row 9 "concat_ws(' ', ruleflg, origtitle, comptitle)")"
   is "useevents" Panda "$(sql "select sub_title from useevents where cnt_eventid = 9")"
   is "done entry of the planned timer" "C PANDA Panda (358)" "$(sql "select concat_ws(' ', state, comptitle, title) from timersdone where id = 10")"

   echo "== for all"
   sql "update epgrules set sources = 'extern,vdr'"; release
   is "changed" "changed: 1" "$(driver check | grep changed)"

   echo "== rule for external sources only"
   sql "update epgrules set sources = 'extern'"; release
   is "DVB restored" "changed: 2" "$(driver check | grep changed)"
   is "titles" "Panda,Panda (358),Panda (359)" "$(sql "select group_concat(title order by eventid) from events")"

   echo "== rule removed"
   sql "delete from epgrules"; release; driver check >/dev/null
   is "all data as before" "$org" "$(sums)"

   echo "== event stored by the VDR meanwhile"
   sql "update parameters set value = 0 where name = 'epgRulesDonesSince'; update events set updsp = 1000"
   rule 1 title '\\s*\\(\\d+\\)\$' 1 '' '' '' vdr
   sql "delimiter //
        create trigger vdr_test after update on parameters for each row begin
           if new.name = 'epgRulesDonesSince' then update events set title = 'Neu', updsp = 2000 where eventid = 10; end if; end//"
   driver check >/dev/null
   sql "drop trigger vdr_test"
   is "isn't overwritten" "Panda,Neu" "$(sql "select group_concat(title order by eventid) from events where source = 'vdr'")"
   is "applied" 1 "$(sql "select count(*) from parameters a, parameters b where a.name = 'epgRulesVersion' and b.name = 'epgRulesApplied' and a.value = b.value")"

   echo "== other programme in the event of a deleted timer"
   reset
   long='Eine Beschreibung, die lang genug ist, um die Sendung wiederzuerkennen'
   event() { sql "insert into events (eventid, channelid, source, updflg, version, tableid, useid, masterid, title, comptitle, shorttext, compshorttext, longdescription, starttime, duration, updsp)
           values ($1, 'Cv', 'vdr', 'P', 1, 78, $1, $1, '$2', '$3', 'Folge 12', 'FOLGE12', $4, $DAY + $1 * 3600, 3600, 1000)"; }
   planned() { sql "insert into timersdone (id, state, source, title, comptitle, shorttext, compshorttext, longdescription, timerid, starttime)
           values ($1, '$2', 'epgd', '$3', '$4', 'Folge 12', 'FOLGE12', $5, $1, $DAY);
        insert into timers (id, vdruuid, eventid, channelid, evtstarttime, source, type, state, action, active, day, starttime, endtime, file, doneid, weekdays, inssp)
           values ($1, 'uuidA', $1, 'Cv', $DAY, 'epgd', 'R', if('$2' = 'D', 'D', 'P'), 'A', 1, unix_timestamp(from_unixtime($DAY, '%Y-%m-%d')), 1155, 1310, 'x', $1, 0, unix_timestamp())"; }
   done_of() { sql "select comptitle from timersdone where id = $1"; }
   event 20 'Zoo (12)' ZOO12 null; planned 20 D Sandmann SANDMANN null
   rule 1 title '\\s*\\(\\d+\\)\$' 1 '' '' '' vdr; driver check >/dev/null
   is "event changed" Zoo "$(row 20 title)"
   is "done entry keeps its texts" SANDMANN "$(done_of 20)"

   echo "== rule removed, without description"
   event 21 'Panda' PANDA null; sql "update events set origtitle = 'Panda (358)', ruleflg = 1 where eventid = 21"; planned 21 C Panda PANDA null
   sql "delete from epgrules"; release; driver check >/dev/null
   is "done entry" PANDA358 "$(done_of 21)"

   echo "== rule removed, the VDR has stored the event before the epgd"
   event 22 'Panda (359)' PANDA359 "'$long'"; planned 22 C Panda PANDA "'$long'"
   sql "update events set updsp = unix_timestamp() - 2 where eventid = 22"
   changed=$(($(date +%s) - 1005)); release; driver check >/dev/null
   is "done entry" PANDA359 "$(done_of 22)"
}

# the search timers must not run with the old texts if the rules can't be applied

failure()
{
   # the events are processed in descending order, these two are stored with the first part

   reset
   driver parse sngtv Ca 2001 "$(xml 'Panda (358)' 'Folge 358' '')" sngtv Cb 2002 "$(xml 'Panda (358)' 'Folge 358' '' 600)"
   sql "update events set useid = masterid"
   master=$(row 2001 masterid)
   sql "insert into vdrs (uuid, name, state, shareinweb, svdrp, mac) values ('uuidA', 'A', 'attached', 1, 0, '00:00:00:00:00:00');
        insert into searchtimers (id, name, active, expression, searchmode, searchfields, repeatfields, state, vdruuid, type, namingmode, modsp, lastrun)
           values (1, 'Panda', 1, 'Panda', 2, 1, 3, '', 'uuidA', 'R', 0, unix_timestamp(), 0);
        insert into events (eventid, channelid, source, updflg, version, tableid, useid, title, comptitle, shorttext, starttime, duration)
           select 1000 + seq, 'Cx', 'xmltv', 'A', 1, 78, 0, 'Serie (1)', 'SERIE1', 'x', $DAY + 86400 + seq * 60, 3600 from seq_1_to_700"

   again() # planned timer for the first event, everything with the old texts. The merge without rules fills the useevents
   {
      sql "delete from epgrules; delete from timers; delete from timersdone; delete from timersdonerules; update searchtimers set active = 0, lastrun = 0;
           delete from parameters where name in ('epgRulesVersion', 'epgRulesApplied', 'epgRulesDonesSince')"
      number; driver check >/dev/null
      sql "delete from epgrules"; release; driver check >/dev/null
      sql "update searchtimers set active = 1, lastrun = 0;
           insert into timersdone (id, state, source, title, comptitle, shorttext, compshorttext, autotimerid, timerid, starttime)
              select 10, 'C', 'epgd', title, comptitle, shorttext, compshorttext, 1, 100, $DAY from events where eventid = 2001;
           insert into timers (id, vdruuid, eventid, channelid, evtstarttime, source, type, state, action, active, day, starttime, endtime, file, autotimerid, doneid, weekdays, inssp)
              values (100, 'uuidA', $master, 'Ca', $DAY, 'epgd', 'R', 'P', 'A', 1, unix_timestamp(from_unixtime($DAY, '%Y-%m-%d')), 1155, 1310, 'Panda', 1, 10, 0, unix_timestamp())"
      number
   }
   timers() { sql "select group_concat(id order by id) from timers"; }
   title()  { sql "select sub_title from useevents where sub_eventid = 2001"; }

   echo "== rules can't be applied completely"
   again
   is "old texts" "Panda (358)" "$(title)"
   sql "delimiter //
        create trigger stop_test before update on events for each row begin if old.eventid = 1010 then signal sqlstate '45000' set message_text = 'stopped'; end if; end//"
   driver search >/dev/null
   is "first part stored" "Panda" "$(row 2001 title)"
   is "search timers didn't run" "0 100" "$(sql "select lastrun from searchtimers") $(timers)"

   echo "== ... for a long time"
   driver search-late >/dev/null
   is "search timers run nevertheless" 1 "$(sql "select lastrun > 0 from searchtimers")"

   echo "== ... and repeated"
   sql "drop trigger stop_test"
   again
   sql "delimiter //
        create trigger stop_test before update on events for each row begin if old.eventid = 1010 then signal sqlstate '45000' set message_text = 'stopped'; end if; end//"
   driver search >/dev/null
   sql "drop trigger stop_test"
   driver search >/dev/null
   is "no second timer for the repeat" "Panda 100 PANDA" "$(title) $(timers) $(sql "select comptitle from timersdone where id = 10")"
   is "search timers were running" 1 "$(sql "select lastrun > 0 from searchtimers")"

   echo "== merge failed"
   again
   sql "delimiter //
        create trigger merge_test before insert on useevents for each row begin signal sqlstate '45000' set message_text = 'stopped'; end//"
   driver search >/dev/null
   is "rules applied, not merged" "Panda Panda (358)" "$(row 2001 title) $(title)"
   is "search timers didn't run" "0 100" "$(sql "select lastrun from searchtimers") $(timers)"
   driver search >/dev/null
   is "nor with the next check" "0 100" "$(sql "select lastrun from searchtimers") $(timers)"
   sql "drop trigger merge_test"
   driver search >/dev/null
   is "merged later" "Panda 100 PANDA" "$(title) $(timers) $(sql "select comptitle from timersdone where id = 10")"
   is "search timers were running" 1 "$(sql "select lastrun > 0 from searchtimers")"
   is "nothing pending" 0 "$(sql "select value from parameters where name = 'epgRulesDonesSince'")"

   echo "== retried within the same process"
   again
   sql "create table fail_test (n int) engine = MyISAM; insert into fail_test values (0);
        delimiter //
        create trigger merge_test before insert on useevents for each row begin
           if (select n from fail_test) = 0 then update fail_test set n = 1; signal sqlstate '45000' set message_text = 'stopped'; end if; end//"
   is "waits before it's repeated" "0 0 1" "$(driver retry | grep '^lastrun' | cut -d' ' -f2- | xargs)"
   sql "drop trigger merge_test; drop table fail_test"
   is "no second timer for the repeat" "100" "$(timers)"

   echo "== the VDRs pause meanwhile"
   again
   sql "create table states (n int auto_increment primary key, state varchar(30));
        delimiter //
        create trigger state_test before update on vdrs for each row begin
           if new.uuid = 'EPGD' and not (new.state <=> old.state) then insert into states (state) values (new.state); end if; end//"
   driver search-standby >/dev/null
   is "states" "standby,busy (match),standby" "$(sql "select group_concat(state order by n) from states")"
   sql "truncate states"
   driver search-standby >/dev/null
   is "not without changed rules" "" "$(sql "select ifnull(group_concat(state order by n), '') from states where state like 'busy%'")"
   sql "drop trigger state_test; drop table states"
}

: >"$WORK/log"
driver init >/dev/null

$GROUP

echo "$GROUP: $passed passed, $failed failed"
[ "$failed" = 0 ]
