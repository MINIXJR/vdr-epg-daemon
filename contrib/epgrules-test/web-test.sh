#!/bin/bash
#
# test of the epghttpd endpoints data/epgrules, save-epgrules, check-epgrules and import-epgrules
#   with a TEST epghttpd and a TEST database, its content is replaced (call from the source root after
#   'make' and db-test.sh, which builds the driver)
#
#   KEEP=1: keep the epghttpd running after the test (for the browser)
#

DB_HOST=${DB_HOST:-127.0.0.1}
DB_PORT=${DB_PORT:-33077}
DB_NAME=${DB_NAME:-rules_web}
DB_USER=${DB_USER:-epg2vdr}
DB_PASS=${DB_PASS:-epg}
HTTP_PORT=${HTTP_PORT:-19998}
NET_DEVICE=${NET_DEVICE:-$(ip -4 route show default | awk '{ print $5; exit }')}
WORK=${WORK:-${TMPDIR:-/usr/local/src/user/CLAUDE_TMP}/epgrules-db-test}
DRIVER=$WORK/driver
W=$WORK/web

if [ "$DB_PORT" = 3306 ] || [ "$DB_NAME" = epg2vdr ] || [ "$HTTP_PORT" = 9999 ]; then
   echo "refusing to run: this looks like the production setup"
   exit 2
fi

mkdir -p "$W/conf" "$W/cache"
cp configs/epg.dat configs/recording.py configs/*.sql "$W/conf/"
cat >"$W/conf/channelmap.conf" <<EOF
sngtv:1:1 = Ca // Ca
sngtv:2:1 = Cb // Cb
xmltv:3:1 = Cx // Cx
vdr:000:0 = Cv // Cv
EOF
cat >"$W/conf/epgd.conf" <<EOF
DbHost = $DB_HOST
DbPort = $DB_PORT
DbName = $DB_NAME
DbUser = $DB_USER
DbPass = $DB_PASS
EpgView = eventsview.sql
EpgViewWeb = eventsviewplain.sql
TheTvDBView = thetvdbview.sql
CachePath = $W/cache
SeriesEnabled = 0
scrapEpg = 0
scrapRecordings = 0
NetDevice = $NET_DEVICE
HttpDevice = $NET_DEVICE
HttpPort = $HTTP_PORT
EOF

mariadb --no-defaults -h"$DB_HOST" -P"$DB_PORT" -u"$DB_USER" -p"$DB_PASS" \
   -e "create database if not exists $DB_NAME character set utf8mb3 collate utf8mb3_general_ci" || exit 2

sql()    { mariadb --no-defaults -N -B -h"$DB_HOST" -P"$DB_PORT" -u"$DB_USER" -p"$DB_PASS" "$DB_NAME" -e "$1"; }
driver() { LANG=de_DE.UTF-8 "$DRIVER" "$W/conf" "$@" >>"$W/log" 2>&1; }

passed=0
failed=0

is()
{
   if [ "$2" = "$3" ]; then
      passed=$((passed+1)); echo "ok   - $1"
   else
      failed=$((failed+1)); echo "FAIL - $1 (expected '$2', got '$3')"
   fi
}

URL="http://$(ip -4 -o addr show "$NET_DEVICE" | awk '{ sub("/.*", "", $4); print $4; exit }'):$HTTP_PORT"

get()  { curl -s -o "$W/out.json" -w '%{http_code}' "$URL/data/$1"; }
post() { curl -s -o "$W/out.json" -w '%{http_code}' -H 'Content-Type: application/json' --data-binary "$2" "$URL/data/$1"; }
out()  { jq -r "$1" "$W/out.json"; }

DAY=$(date -d "2 days 12:00" +%s)

xml() { printf '<title>%s</title><shorttext>%s</shorttext><longdescription>%s</longdescription><starttime>%s</starttime><duration>3600</duration>' "$1" "$2" "$3" $((DAY + $4*60)); }

: >"$W/log"
driver init
sql "set foreign_key_checks = 0; truncate events; truncate useevents; truncate timers; truncate timersdone; truncate epgrules; truncate users; delete from vdrs where uuid != 'epgd';
     delete from parameters where name in ('epgRulesVersion', 'epgRulesApplied', 'epgRulesDonesSince', 'needLogin'); update vdrs set pid = null"
driver parse sngtv Ca 1 "$(xml 'Panda (358)' 'Folge 358' Text 0)" sngtv Ca 2 "$(xml 'Tatort: Über Bord' '' Text 60)" \
             sngtv Cb 3 "$(xml 'Andere (2)' Folge "$(printf 'Ä%.0s' {1..400})Ende" 0)" xmltv Cx 4 "$(xml 'Panda (359)' 'Folge 359' Text 0)"
sql "insert into vdrs (uuid, name, state, svdrp) values ('uuidA', 'A', 'attached', 0);
     insert into timers (id, vdruuid, eventid, channelid, type, state, action, active) values (100, 'uuidA', (select masterid from events where eventid = 1), 'Ca', 'R', 'P', 'A', 1),
        (101, 'uuidA', (select masterid from events where eventid = 1), 'Ca', 'R', 'D', 'A', 1),
        (102, 'uuidA', (select masterid from events where eventid = 3), 'Cb', 'R', 'u', 'M', 1),
        (103, 'uuidA', (select masterid from events where eventid = 3), 'Cb', 'R', 'P', 'A', 0),
        (104, 'uuidA', (select masterid from events where eventid = 3), 'Cb', 'R', null, 'C', 1)"

LANG=de_DE.UTF-8 ./epghttpd -n -t -c "$W/conf" -w "$PWD/http/www" -l 7 -i "$W/pid" >"$W/httpd.log" 2>&1 </dev/null &
HTTPD=$!
trap '[ -n "$KEEP" ] || { kill $HTTPD; wait $HTTPD; } 2>/dev/null' EXIT
for i in {1..60}; do curl -s -o /dev/null "$URL/" && break; sleep 0.3; done

R='{"active":true,"name":"Nummer","sources":"extern","channels":"","condfield":"shorttext","condpattern":".+","condflags":"","field":"title","pattern":"\\s*\\(\\d+\\)$","flags":"","substitute":true,"replacement":""}'
G='{"active":true,"name":"Tatort <b>\"&\\</b>","sources":"sngtv, xmltv","channels":"Ca, Cb","condfield":"","condpattern":"","condflags":"","field":"title","pattern":"^(?<title>Tatort): (?<shorttext>.*)$","flags":"i","substitute":false,"replacement":""}'
list() { local v=$1; shift; local IFS=,; echo "{\"version\":$v,\"rules\":[$*]}"; }
with() { jq -c "$2" <<<"$1"; }
tables() { sql "checksum table epgrules, events, useevents, timers, timersdone, parameters" | md5sum; }

echo "== files"
is "page of the rules" 200 "$(curl -s -o "$W/out.json" -w '%{http_code}' "$URL/js/pages/epgrules.js")"

echo "== empty"
is "status" 200 "$(get epgrules)"
is "no rules, sources" "0 0 sngtv,xmltv" "$(out '"\(.version) \(.rules | length) \(.sources | join(","))"')"

echo "== preview"
before=$(tables)
is "status" 200 "$(post check-epgrules "$(list 0 "$R" "$G")")"
is "counts" "4 4 3" "$(out '"\(.events) \(.changed) \(.timers)"')"
is "example" "Panda (358)|Panda" "$(out '[.examples[] | select(.channel == "Ca" and .field == "title")][0] | "\(.before)|\(.after)"')"
is "from the title to the shorttext" "|Über Bord" "$(out '.examples[] | select(.field == "shorttext") | "\(.before)|\(.after)"')"
is "long text is shortened around the change" 200 "$(post check-epgrules "$(list 0 "$(with "$R" '.field="description" | .condfield="" | .condpattern="" | .pattern="Ende$"')")")"
is "... valid UTF-8" "yes" "$(out '.examples[0] | if (.before | endswith("Ende")) and (.before | length) < 200 and (.before | contains("\ufffd") | not) then "yes" else .before end')"
is "nothing stored" "$before" "$(tables)"

echo "== save"
is "status" 200 "$(post save-epgrules "$(list 0 "$R" "$G")")"
version=$(out .version)
is "read again" 200 "$(get epgrules)"
is "version" "$version" "$(out .version)"
is "order and special characters" 'Nummer|Tatort <b>"&\</b>' "$(out '.rules | map(.name) | join("|")')"
is "pattern" '\s*\(\d+\)$' "$(out '.rules[0].pattern')"
is "lists without blanks" "sngtv,xmltv Ca,Cb" "$(out '.rules[1] | "\(.sources) \(.channels)"')"
is "number of events" "3 1" "$(out '"\(.rules[0].count) \(.rules[1].count)"')"
is "preview without changes" "200 0" "$(post check-epgrules "$(list 0 "$R" "$G")") $(out .changed)"
driver check
is "applied by the epgd" "Panda,Tatort,Andere,Panda" "$(sql "select group_concat(title order by eventid) from events")"
get epgrules >/dev/null
is "number of events from the originals" "3 1" "$(out '"\(.rules[0].count) \(.rules[1].count)"')"
is "preview of removed rules" "200 4 Panda (358)" "$(post check-epgrules "$(list 0)") $(out '"\(.changed) \([.examples[] | select(.channel == "Ca" and .field == "title")][0].after)"')"

echo "== recorded with the title of the provider"
donestate() { curl -s "$URL/data/event?id=$(sql "select masterid from events where eventid = 1")" | jq -r '.. | .donestate? // empty'; }
is "before" "" "$(donestate)"
sql "insert into timersdone (id, state, title, comptitle, shorttext, compshorttext, channelid, starttime, updsp) values (900, 'R', 'Panda (358)', 'PANDA358', 'Folge 358', 'FOLGE358', 'Ca', 1000, 1000);
     insert into timersdonerules (doneid, comptitle, compshorttext, updsp) values (900, 'PANDA', 'FOLGE358', 2000)"
is "found by the corrected title" R "$(donestate)"
modified() { curl -s -o /dev/null -w '%{http_code}' -H "Cache-Control: max-age=0" -H "If-Modified-Since: $1" "$URL/data/event?id=$(sql "select masterid from events where eventid = 1")"; }
since=$(curl -s -D - -o /dev/null "$URL/data/event?id=$(sql "select masterid from events where eventid = 1")" | tr -d '\r' | sed -n 's/^[Ll]ast-[Mm]odified: //p')
is "unchanged -> from the cache of the browser" 304 "$(modified "$since")"
sleep 1.1
sql "delete from timersdonerules"
is "rules removed -> state sent again" 200 "$(modified "$since")"
sql "delete from timersdone where id = 900"

echo "== DVB"
sql "insert into events (eventid, channelid, source, updflg, version, tableid, useid, masterid, title, shorttext, starttime, duration)
        values (9, 'Cv', 'vdr', 'P', 1, 78, 9, 9, 'Panda (360)', 'Folge 360', $DAY, 3600)"
is "not read without a rule for it" "200 4" "$(post check-epgrules "$(list 0 "$R")") $(out .events)"
is "preview" "200 5 Panda (360)|Panda" "$(post check-epgrules "$(list 0 "$(with "$R" '.sources="extern,vdr"')" "$G")") $(out '"\(.events) \(.examples[] | select(.channel == "Cv") | "\(.before)|\(.after)")"')"
is "saved" 200 "$(post save-epgrules "$(list "$version" "$(with "$R" '.sources="vdr"')")")"; version=$(out .version)
is "number of events" "200 1" "$(get epgrules) $(out '.rules[0].count')"
is "preview of the removed rule" "200 1" "$(post check-epgrules "$(list 0)") $(out .changed)"
sql "delete from events where eventid = 9"

echo "== order"
A=$(with "$R" '.name="a" | .condfield="" | .condpattern="" | .pattern="^Panda" | .replacement="Bär"'); B=$(with "$A" '.name="b" | .pattern="^Bär" | .replacement="Wolf"')
post save-epgrules "$(list "$version" "$B" "$A")" >/dev/null; version=$(out .version)
is "two swapped rules" "200 2" "$(post check-epgrules "$(list 0 "$A" "$B")") $(out .changed)"

echo "== several fields"
F=$(with "$R" '.field="title,shorttext,description" | .pattern="Panda" | .replacement="Tiger" | .condfield="" | .condpattern=""')
is "preview" "200 Tiger (358)" "$(post check-epgrules "$(list 0 "$F")") $(out '[.examples[] | select(.channel == "Ca" and .field == "title")][0].after')"
is "groups of several fields" 400 "$(post check-epgrules "$(list 0 "$(with "$F" '.substitute=false | .pattern="(?<title>a)"')")")"
is "column is long enough" 1 "$(sql "select character_maximum_length >= 27 from information_schema.columns where table_schema = database() and table_name = 'epgrules' and column_name = 'field'")"

echo "== refused"
before=$(tables)
is "conflict" 409 "$(post save-epgrules "$(list 1 "$R")")"
is "broken pattern" 400 "$(post save-epgrules "$(list "$version" "$R" "$(with "$R" '.name="kaputt" | .pattern="(a"')")")"
is "... with the name of the rule" yes "$(out .result.message | grep -q "'kaputt'" && echo yes)"
is "unknown field" 400 "$(post save-epgrules "$(list "$version" "$(with "$R" '.field="channelid"')")")"
is "no source" 400 "$(post save-epgrules "$(list "$version" "$(with "$R" '.sources=" , "')")")"
is "source" 400 "$(post save-epgrules "$(list "$version" "$(with "$R" ".sources=\"a'b\"")")")"
is "channel" 400 "$(post save-epgrules "$(list "$version" "$(with "$R" '.channels="C a;b"')")")"
is "no name" 400 "$(post save-epgrules "$(list "$version" "$(with "$R" '.name=" "')")")"
is "pattern too long" 400 "$(post save-epgrules "$(list "$version" "$(with "$R" '.pattern="ä"*501')")")"
sql "update events set origlongdescription = longdescription, longdescription = repeat('ein Satz - mit Strich ', 140), complongdescription = null"
sql "insert into events (eventid, channelid, source, updflg, version, tableid, useid, masterid, title, longdescription, starttime, duration)
        select 5000 + seq, 'Ca', 'sngtv', 'A', 1, 78, 0, 900000 + seq, 'x', repeat('ein Satz - mit Strich ', 140), unix_timestamp() + 90000, 3600 from seq_1_to_3000"
before=$(tables)
is "too expensive" 400 "$(post save-epgrules "$(list "$version" "$(with "$R" '.field="description" | .condfield="" | .condpattern="" | .pattern="(.+) - (.+)[:] (\\d+)$"')")")"
is "... with the reason" yes "$(out .result.message | grep -q "zu aufwendig" && echo yes)"
is "check the rule only" "200 null" "$(post check-epgrules "$(list 0 "$R" | jq -c '.validate = true')") $(out .events)"
is "... broken" 400 "$(post check-epgrules "$(list 0 "$(with "$R" '.pattern="(a"')" | jq -c '.validate = true')")"
sql "delete from events where eventid > 5000; update events set longdescription = origlongdescription, origlongdescription = null"
before=$(tables)
is "no list" 400 "$(post save-epgrules "{\"version\":$version}")"
is "wrong types" 400 "$(post save-epgrules "{\"version\":$version,\"rules\":[1,{\"name\":5}]}")"
is "nothing stored" "$before" "$(tables)"
is "still running" 200 "$(get epgrules)"

echo "== import"
is "status" 200 "$(post import-epgrules "$(jq -nc '{text: "# Nummern\ntitle=s/ \\(\\d+\\)$//\n\nkaputt\nshorttext=m/^(?<year>\\d+)$/\n"}')")"
is "lines" "true Nummern,false ,true Untertitel: ^(?<year>\\d+)\$" "$(out '.lines | map("\(.ok) \(.rule.name // "")") | join(",")')"
is "rules are switched off" "false" "$(out '[.lines[] | select(.ok) | .rule.active] | unique | join(",")')"
is "nothing stored" "$before" "$(tables)"

echo "== rights"
sql "replace into parameters (owner, name, value, inssp, updsp) values ('webif', 'needLogin', '1', unix_timestamp(), unix_timestamp())"
is "read without login" 401 "$(get epgrules)"
for u in save check import; do is "$u without login" 401 "$(post $u-epgrules "$(list "$version" "$R")")"; done
sql "insert into users (user, passwd, active, rights) values ('reader', md5('test'), 1, 1)"
sid=$(curl -s -H 'Content-Type: application/json' -d "{\"user\":\"reader\",\"md5\":\"$(printf test | md5sum | cut -c1-32)\"}" "$URL/data/login" | jq -r '.session // .sid // empty')
echo "$sid" >"$W/sid"
sql "delete from parameters where name = 'needLogin'; delete from users"

echo "web: $passed passed, $failed failed"
[ -n "$KEEP" ] && echo "epghttpd $HTTPD at $URL"
[ "$failed" = 0 ]
