#!/bin/bash
#
# test of the access of the VDRs to data/timerconflicts (address and token at the parameters table)
#   against a TEST database (copy of real data) with a TEST epghttpd (call from the source root)
#
#   TLS=1: the same with TLS (HttpTls of the test config)
#

SRC=${SRC:-$(pwd)}
CONF=${CONF:-/usr/local/src/user/CLAUDE_TMP/osdc-test/etc}
WORK=${WORK:-/usr/local/src/user/CLAUDE_TMP/osdc-test}

confValue() { sed -n "s/^ *$1 *= *//p" "$CONF/epgd.conf" | tail -1; }

DB_HOST=$(confValue DbHost)
DB_PORT=$(confValue DbPort)
DB_NAME=$(confValue DbName)
DB_USER=$(confValue DbUser)
DB_PASS=$(confValue DbPass)
HTTP_PORT=$(confValue HttpPort)
HTTP_DEVICE=$(confValue HttpDevice)
HTTP_IP=${HTTP_IP:-$(ip -4 -o addr show "$HTTP_DEVICE" | awk '{ sub("/.*", "", $4); print $4; exit }')}
SCHEME=$([ "$TLS" = "1" ] && echo https || echo http)
BASE="$SCHEME://$HTTP_IP:$HTTP_PORT"
URL="$BASE/data"

# refuse anything which looks like the production setup

if [ "$DB_PORT" = "3306" ] || [ "$HTTP_PORT" = "9999" ] || [ -z "$DB_PORT" ] || [ -z "$HTTP_PORT" ]; then
   echo "refusing to run: '$CONF/epgd.conf' isn't a test config (DbPort '$DB_PORT', HttpPort '$HTTP_PORT')"
   exit 2
fi

sql() { mariadb -N -B -h"$DB_HOST" -P"$DB_PORT" -u"$DB_USER" -p"$DB_PASS" "$DB_NAME" -e "$1"; }
parameter() { sql "select ifnull(value,'') from parameters where owner = '$1' and name = '$2'"; }
needLogin() { sql "replace into parameters (owner, name, value, inssp, updsp) values ('webif', 'needLogin', '$1', unix_timestamp(), unix_timestamp())"; }

failed=0
passed=0

check()
{
   if [ "$2" = "$3" ]; then
      passed=$((passed+1))
      echo "ok   - $1"
   else
      failed=$((failed+1))
      echo "FAIL - $1 (expected '$2', got '$3')"
   fi
}

# HTTP status of a request, the answer is at $WORK/out.json

get() { local u=$1; shift; curl -k -s -o "$WORK/out.json" -w '%{http_code}' "$@" "$URL/$u"; }
post() { local u=$1 d=$2; shift 2; curl -k -s -o "$WORK/out.json" -w '%{http_code}' -H 'Content-Type: application/json' -d "$d" "$@" "$URL/$u"; }

refused() { [ "$1" = "401" ] && echo refused || echo "$1"; }

sql "update vdrs set svdrp = 0 where svdrp > 0"          # never trigger the real VDRs
sql "delete from parameters where owner = 'epgd' and name in ('webifUrl', 'vdrToken')"
oldLogin=$(parameter webif needLogin)

# own config with a mail script which writes its arguments

SOURCE_CONF=$CONF
CONF=$WORK/conf
rm -rf "$CONF"
mkdir -p "$CONF"
cp "$SOURCE_CONF"/* "$CONF/" 2>/dev/null
printf '#!/bin/bash\nprintf "%%s\\n" "$@" >"%s/mail.txt"\n' "$WORK" >"$WORK/mail.sh"
printf '#!/bin/bash\ntouch "%s/other"\n' "$WORK" >"$WORK/other.sh"
chmod +x "$WORK/mail.sh" "$WORK/other.sh"
echo "MailScript = $WORK/mail.sh" >>"$CONF/epgd.conf"

HTTPD=
start()                                                 # eloquence 63: with the headers and the stored values
{
   "$SRC/epghttpd" -w "$SRC/http/www" -n -t -c "$CONF" -l 63 -i "$WORK/pid" >>"$WORK/httpd.log" 2>&1 </dev/null &
   HTTPD=$!

   for i in $(seq 1 30); do
      curl -k -s -o /dev/null "$BASE/" && return
      sleep 1
   done

   echo "test epghttpd doesn't answer at $BASE, see '$WORK/httpd.log'"
   exit 2
}
stop() { kill $HTTPD 2>/dev/null; wait $HTTPD 2>/dev/null; }

: >"$WORK/httpd.log"
trap 'stop; needLogin "${oldLogin:-0}"; rm -f debug-dump.json' EXIT
start

token=$(parameter epgd vdrToken)
right=(-H "X-Epg2vdr-Token: $token")

check "webifUrl is the address of epghttpd" "$BASE" "$(parameter epgd webifUrl)"
check "vdrToken has at least 32 characters" yes "$([ ${#token} -ge 32 ] && echo yes)"

needLogin 0

check "no login needed, without token" 200 "$(get timerconflicts)"

needLogin 1

check "login needed, without token" 401 "$(get timerconflicts)"
check "login needed, wrong token" 401 "$(get timerconflicts -H 'X-Epg2vdr-Token: wrong')"
check "login needed, empty token" 401 "$(get timerconflicts -H 'X-Epg2vdr-Token;')"
check "login needed, right token" 200 "$(get timerconflicts "${right[@]}")"
check "conflicts delivered" array "$(jq -r '.conflicts | type' "$WORK/out.json")"
check "right token, recordings" 401 "$(get recordings "${right[@]}")"
check "right token, timerconflicts/x" no "$([ "$(get timerconflicts/x "${right[@]}")" = "200" ] && echo yes || echo no)"
check "right token, post move-timer" refused "$(refused "$(post move-timer '{"id":1,"vdruuid":"x"}' "${right[@]}")")"
check "right token, post save-timer" refused "$(refused "$(post save-timer '{"timers":[]}' "${right[@]}")")"
check "right token, post timerconflicts" refused "$(refused "$(post timerconflicts '{}' "${right[@]}")")"
check "the token isn't kept for the next request" 401 "$(get timerconflicts)"

for path in /../../../../../../../etc/hostname /..%2f..%2f..%2f..%2f..%2f..%2f..%2fetc/hostname; do
   check "file outside of the web directory: $path" 404 "$(curl -k -s --path-as-is -o /dev/null -w '%{http_code}' "$BASE$path")"
done

check "file above of the web directory, url without leading slash" 404 "$(curl -k -s --request-target ../www/index.html -o /dev/null -w '%{http_code}' "$BASE")"

needLogin 0

# mails: nothing of the request may be executed

sendmail() { rm -f "$WORK/mail.txt" "$WORK/injected"; post sendmail "$(jq -n --arg r "$1" --arg s "$2" '{receiver: $r, subject: $s, body: "a \"b\" $(c)", mimetype: "text/plain"}')"; }

check "mail" 200 "$(sendmail 'a@example.org b@example.org' "it's a test")"
check "arguments of the mail script" "it's a test|a \"b\" \$(c)|text/plain|a@example.org|b@example.org|" "$(tr '\n' '|' <"$WORK/mail.txt")"
sendmail "x; touch $WORK/injected" test >/dev/null
check "command in the receiver not executed" no "$([ -e "$WORK/injected" ] && echo yes || echo no)"
sendmail a@example.org "x'; touch $WORK/injected; '" >/dev/null
check "command in the subject not executed" no "$([ -e "$WORK/injected" ] && echo yes || echo no)"

# the mail command takes '-x' as option, '|x' as program and '/x' as file

for r in --exec=x '|/bin/sh' '|/bin/sh ,' /tmp/x; do
   check "receiver '$r' rejected" "400 no" "$(sendmail "$r" test) $([ -e "$WORK/mail.txt" ] && echo yes || echo no)"
done

check "invalid receiver ignored, the other one kept" "200 a@example.org" "$(sendmail '|/bin/sh,a@example.org' test) $(tail -1 "$WORK/mail.txt")"
check "list with comma" "200 a@example.org,root" "$(sendmail 'a@example.org,root' test) $(tail -1 "$WORK/mail.txt")"
sendmail a@example.org $'x\nBcc: b@example.org' >/dev/null
check "no additional header by the subject" "x Bcc: b@example.org" "$(head -1 "$WORK/mail.txt")"

# the scripts are set by the epgd.conf only, not by the web interface or the database

for name in mailScript vdrStartScript; do
   old=$(sql "select count(*), ifnull(max(value),'') from parameters where owner = 'epgd' and name = '$name'")
   check "save $name rejected" 409 "$(post save-parameters "{\"parameters\":[{\"owner\":\"epgd\",\"name\":\"$name\",\"value\":\"$WORK/other.sh\"}]}")"
   check "$name unchanged" "$old" "$(sql "select count(*), ifnull(max(value),'') from parameters where owner = 'epgd' and name = '$name'")"
   sql "replace into parameters (owner, name, value, inssp, updsp) values ('epgd', '$name', '$WORK/other.sh', unix_timestamp(), unix_timestamp())"
done

rm -f "$WORK/other"
check "mail with a script at the database" "200 a@example.org" "$(sendmail a@example.org test) $(tail -1 "$WORK/mail.txt" 2>/dev/null)"
uuid=$(sql "select uuid from vdrs where uuid not in ('epgd', 'epghttpd') limit 1")
sql "update vdrs set svdrp = 1, ip = '127.0.0.1', mac = null where uuid = '$uuid'"          # host running, VDR not
check "start of a VDR without script" 500 "$(get "wakeupvdr?uuid=$uuid")"
check "no script configured" "Host läuft, VDR ist nicht gestartet - kein Start-Skript konfiguriert" "$(jq -r '.. | .message? // empty' "$WORK/out.json")"
sql "update vdrs set svdrp = 0 where uuid = '$uuid'"
check "script of the database not executed" no "$([ -e "$WORK/other" ] && echo yes || echo no)"
sql "delete from parameters where owner = 'epgd' and name in ('mailScript', 'vdrStartScript')"
get parameters >/dev/null
check "parameters without the scripts" 0 "$(grep -cE 'mailScript|vdrStartScript' "$WORK/out.json")"

check "parameters delivered" 200 "$(get parameters)"
check "parameters without the hidden ones" 0 "$(grep -cE 'vdrToken|webifUrl' "$WORK/out.json")"

for name in vdrToken webifUrl; do
   old=$(parameter epgd $name)
   check "save $name rejected" 409 "$(post save-parameters "{\"parameters\":[{\"owner\":\"epgd\",\"name\":\"$name\",\"value\":\"x\"}]}")"
   check "$name unchanged" "$old" "$(parameter epgd $name)"
done

old=$(parameter epgd messageHistory)
check "save of a visible parameter" 200 "$(post save-parameters '{"parameters":[{"owner":"epgd","name":"messageHistory","value":"31"}]}')"
check "visible parameter stored" 31 "$(parameter epgd messageHistory)"
sql "update parameters set value = '${old:-30}' where owner = 'epgd' and name = 'messageHistory'"

# restart: token kept, a changed address is corrected

sql "update parameters set value = 'http://192.0.2.1:1' where owner = 'epgd' and name = 'webifUrl'"
stop
start
check "token kept at restart" "$token" "$(parameter epgd vdrToken)"
check "address corrected at restart" "$BASE" "$(parameter epgd webifUrl)"

check "headers logged" yes "$(grep -qi "Header: 'X-Epg2vdr-Token'" "$WORK/httpd.log" && echo yes)"
check "token not logged" 0 "$(grep -c "$token" "$WORK/httpd.log")"

# start of a VDR by the script of the epgd.conf, only with values of the database

printf '#!/bin/bash\necho "started $1|$2|$3"\n' >"$WORK/startvdr.sh"
chmod +x "$WORK/startvdr.sh"
echo "VdrStartScript = $WORK/startvdr.sh" >>"$CONF/epgd.conf"
stop
start
needLogin 0
sql "update vdrs set svdrp = 1, name = 'it\\'s; one' where uuid = '$uuid'"
check "start of a VDR" "200 started it's; one|127.0.0.1|$uuid" "$(get "wakeupvdr?uuid=$uuid") $(jq -r '.. | .message? // empty' "$WORK/out.json")"
rm -f "$WORK/other"
curl -k -s -G -o /dev/null --data-urlencode "uuid=$(printf '%-40s' "$uuid")'; $WORK/other.sh; '" "$URL/wakeupvdr"
check "command in the uuid not executed" no "$([ -e "$WORK/other" ] && echo yes || echo no)"
sql "update vdrs set svdrp = 0, name = 'test' where uuid = '$uuid'"

# start without a usable database: wait for it instead of a crash

stop
mkdir -p "$WORK/nodb"
cp "$CONF"/* "$WORK/nodb/" 2>/dev/null
sed -i "s/^DbName.*/DbName = ${DB_NAME}_missing/" "$WORK/nodb/epgd.conf"
"$SRC/epghttpd" -w "$SRC/http/www" -n -t -c "$WORK/nodb" -l 7 -i "$WORK/pid" >"$WORK/nodb.log" 2>&1 </dev/null &
HTTPD=$!
sleep 4
check "running without a usable database" yes "$(kill -0 $HTTPD 2>/dev/null && echo yes || echo no)"

echo "$passed passed, $failed failed"
[ $failed = 0 ]
