#!/bin/bash
# Move taken timers to an other VDR, see README
#   usage: move-timers.sh <from> <to> <timer id> ...
# delete at the source, wait for the confirmation, then create at the target
# (deleting later would set the done entry to 'D')
set -euo pipefail
[ $# -ge 3 ] || { echo "usage: $0 <from> <to> <timer id> ..."; exit 2; }
FROM=$1; TO=$2; shift 2
M="mysql -uepg2vdr -pepg epg2vdr -Nse"; 
uuid() { $M "select uuid from vdrs where name='$1' and uuid not in ('epgd','epghttpd')"; }
S=$(uuid "$FROM"); Y=$(uuid "$TO")
[ -n "$S" ] && [ -n "$Y" ] || { echo "unknown VDR '$FROM' or '$TO'"; exit 1; }
ids=$(IFS=,; echo "$*"); n=$#
mysqldump -uepg2vdr -pepg --single-transaction --where="id in ($ids)" epg2vdr timers > timers-$(date +%H%M%S).sql
cols=$($M "select group_concat(column_name) from information_schema.columns where table_schema='epg2vdr' and table_name='timers' and column_name not in ('id','vdruuid','action','inssp','updsp')")
if [ "${RESUME:-0}" = 0 ]; then
[ "$($M "select state from vdrs where uuid='epgd'")" = standby ] || { echo "epgd is busy, try again later"; exit 1; }
[ "$($M "select count(*) from timers where id in ($ids) and vdruuid='$S' and state='P' and action='A'")" = $n ] || { echo "not all timers are planned and taken at $FROM"; exit 1; }
$M "update timers set action='D',source='webif',updsp=unix_timestamp() where id in ($ids) and vdruuid='$S'"
fi
svdrpsend -d "$FROM" PLUG epg2vdr TIMERJOB | grep ^9 || true
for ((i=0;i<${WAIT:-20};i++)); do [ "$($M "select count(*) from timers where id in ($ids) and vdruuid='$S' and state='D' and action='A'")" = $n ] && break; sleep 1; done
[ "$($M "select count(*) from timers where id in ($ids) and vdruuid='$S' and state='D' and action='A'")" = $n ] || { echo "delete not confirmed, continue with RESUME=1"; exit 1; }
first=$($M "insert into timers ($cols,vdruuid,action,inssp,updsp) select ${cols/state/\'P\'},'$Y','C',unix_timestamp(),unix_timestamp() from timers where id in ($ids) and vdruuid='$S'; select last_insert_id()")
svdrpsend -d "$TO" PLUG epg2vdr TIMERJOB | grep ^9 || true
for ((i=0;i<${WAIT:-20};i++)); do [ "$($M "select count(*) from timers where id>=$first and vdruuid='$Y' and action='C'")" = 0 ] && break; sleep 1; done
mysql -uepg2vdr -pepg epg2vdr -t -e "select t.id,left(t.vdruuid,8) vdr,t.state,t.action,d.state done,d.timerid,t.priority p,t.lifetime l,from_unixtime(t.day,'%d.%m.') d,t.starttime s,t.endtime e,left(t.file,60) file,t.info from timers t left join timersdone d on d.id=t.doneid where t.doneid in (select doneid from timers where id in ($ids))"
