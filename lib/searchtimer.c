/*
 * searchtimer.c
 *
 * See the README file for copyright information
 *
 */

#include "python.h"
#include "searchtimer.h"

#include <algorithm>
#include <list>
#include <set>

// INFO of timers deleted by epgd to move them (and of withdrawn copies), to distinguish them from the
//   ones deleted by the user

static const char* infoMoved = "moved automatically";

// info of the timers removed by recheckTimer(), the search timer may create a new one for the same event

static const char* infoRechecked = "removed by the check of the search timer";

// a failed timer is requested again as long as its counter (RETRYS) isn't above this value

static const int maxRetrys = 3;

// info of done entries whose broadcast is over without a recording, see closeMissedDones()

static const char* infoMissed = "Not recorded, the broadcast was missed";
const int missedMinTime {30 * tmeSecondsPerMinute};       // after the end of the event, more than the usual margin

// recheckTimer() doesn't touch a timer whose recording may start any moment

const int recheckMinTime {30 * tmeSecondsPerMinute};

// info of timers removed by epgd since their event has left the EPG, not by the user

static const char* infoEventGone = "removed, the event is no longer in the EPG";

//***************************************************************************
//
//***************************************************************************

int cSearchTimer::searchField[] =
{
   sfTitle,
   sfFolge,
   sfDescription,
   sfActor,
   0
};

const char* cSearchTimer::searchFieldName[] =
{
   "TITLE",
   "SHORTTEXT",
   "LONGDESCRIPTION",
   "ACTOR",
   0
};

int cSearchTimer::repeadCheckField[] =
{
   sfTitle,             // 1
   sfFolge,             // 2
   sfDescription,       // 4

   0
};

const char* cSearchTimer::repeadCheckFieldName[] =
{
   "COMPTITLE",           // <- "EPISODECOMPNAME" <- "EPISODECOMPSHORTNAME"
   "COMPSHORTTEXT",       // <- "EPISODECOMPPARTNAME"
   "COMPLONGDESCRIPTION",

   0
};

//***************************************************************************
// Is Same Timer Name
//  - VDR uses '|' as placeholder for ':' in its timers, therefore a '|' of a calculated name
//    is reported as ':' by the VDR. This isn't a change, otherwise the timer would be updated
//    on every check
//***************************************************************************

static bool isSameTimerName(const char* a, const char* b)
{
   return strReplace("|", ":", a) == strReplace("|", ":", b);
}

//***************************************************************************
// Class Search Timer
//***************************************************************************

cSearchTimer::cSearchTimer(cFrame* aParent)
   : startValue("START", cDBS::ffInt, 10),
     endValue("END", cDBS::ffInt, 10)
{
   parent = aParent;
   connection = 0;
   useeventsDb = 0;
   searchtimerDb = 0;
   timerDb = 0;
   timersDoneDb = 0;
   mapDb = 0;
   vdrDb = 0;

   selectChannelFromMap = 0;
   selectDoneTimer = 0;
   selectActiveSearchtimers = 0;
   selectSearchtimerMaxModSp = 0;
   selectAllTimer = 0;
   selectTimerByAiring = 0;
   selectRPTimerByEvent = 0;
   selectTimerByEventId = 0;
   selectVdrDevices = 0;
   selectAllVdrs = 0;
   selectVdrChannels = 0;
   selectFailedTimerByEvent = 0;
   selectSearchTimerByName = 0;
   selectSearchTimerById = 0;
   selectEvent = 0;

   lastSearchTimerUpdate = 0;

   ptyRecName = new Python("recording", "name");
}

cSearchTimer::~cSearchTimer()
{
   delete ptyRecName;
}

int cSearchTimer::init(const char* confDir)
{
   if (ptyRecName->init(confDir) != success)
   {
      tell("Error: Init of python script recording.py failed, aborting");
      return fail;
   }

   return done;
}

int cSearchTimer::initDb()
{
   int status = success;

   exitDb();

   connection = new cDbConnection();

   useeventsDb = new cDbTable(connection, "useevents");
   if ((status = useeventsDb->open(yes) != success)) return status;

   searchtimerDb = new cDbTable(connection, "searchtimers");
   if (searchtimerDb->open(yes) != success) return fail;

   timerDb = new cDbTable(connection, "timers");
   if (timerDb->open(yes) != success) return fail;

   timersDoneDb = new cDbTable(connection, "timersdone");
   if (timersDoneDb->open(yes) != success) return fail;

   timersDoneRulesDb = new cDbTable(connection, "timersdonerules");
   if (timersDoneRulesDb->open(yes) != success) return fail;

   mapDb = new cDbTable(connection, "channelmap");
   if ((status = mapDb->open(yes)) != success) return status;

   vdrDb = new cDbTable(connection, "vdrs");
   if ((status = vdrDb->open(yes)) != success) return status;

   vdrDevicesDb = new cDbTable(connection, "vdrdevices");
   if ((status = vdrDevicesDb->open(yes)) != success) return status;

   vdrChannelsDb = new cDbTable(connection, "vdrchannels");
   if ((status = vdrChannelsDb->open(yes)) != success) return status;

   // ----------
   // select ...
   //     from searchtimers
   //  where state <> 'D' and active > 0
   //      and (type = 'R' or type is null)

   selectActiveSearchtimers = new cDbStatement(searchtimerDb);

   selectActiveSearchtimers->build("select ");
   selectActiveSearchtimers->bindAllOut();
   selectActiveSearchtimers->bind("UPDSP", cDBS::bndOut, ", ");
   selectActiveSearchtimers->bind("INSSP", cDBS::bndOut, ", ");
   selectActiveSearchtimers->build(" from %s where %s <> 'D' and %s > 0 and (%s = 'R' or %s is null)",
                                   searchtimerDb->TableName(),
                                   searchtimerDb->getField("STATE")->getDbName(),
                                   searchtimerDb->getField("ACTIVE")->getDbName(),
                                   searchtimerDb->getField("TYPE")->getDbName(),
                                   searchtimerDb->getField("TYPE")->getDbName());

   status += selectActiveSearchtimers->prepare();

   // --------------------
   // select max(modsp) from searchtimers

   selectSearchtimerMaxModSp = new cDbStatement(searchtimerDb);

   selectSearchtimerMaxModSp->build("select ");
   selectSearchtimerMaxModSp->bind("MODSP", cDBS::bndOut, "max(");
   selectSearchtimerMaxModSp->build(") from %s", searchtimerDb->TableName());

   status += selectSearchtimerMaxModSp->prepare();

   // ----------
   // select * from searchtimers
   //   where state != 'D'
   //         and name = ?

   selectSearchTimerByName = new cDbStatement(searchtimerDb);

   selectSearchTimerByName->build("select ");
   selectSearchTimerByName->bindAllOut();
   selectSearchTimerByName->build(" from %s where %s != 'D'",
                                  searchtimerDb->TableName(),
                                  searchtimerDb->getField("STATE")->getDbName());
   selectSearchTimerByName->bind("NAME", cDBS::bndIn | cDBS::bndSet, " and ");

   status += selectSearchTimerByName->prepare();

   // ----------
   // select * from searchtimers
   //   where state != 'D'
   //         and id = ?

   selectSearchTimerById = new cDbStatement(searchtimerDb);

   selectSearchTimerById->build("select ");
   selectSearchTimerById->bindAllOut();
   selectSearchTimerById->build(" from %s where %s != 'D'",
                                  searchtimerDb->TableName(),
                                  searchtimerDb->getField("STATE")->getDbName());
   selectSearchTimerById->bind("ID", cDBS::bndIn | cDBS::bndSet, " and ");

   status += selectSearchTimerById->prepare();

   // ----------
   // select id
   //   from timersdone
   //    ...

   selectDoneTimer = new cDbStatement(timersDoneDb);

   // selectDoneTimer - will build and prepared later at runtime ...

   // ----------
   // select channelname
   //   from channelmap

   selectChannelFromMap = new cDbStatement(mapDb);

   selectChannelFromMap->build("select ");
   selectChannelFromMap->bindAllOut();
   selectChannelFromMap->build(" from %s where ", mapDb->TableName());
   selectChannelFromMap->bind("CHANNELID", cDBS::bndIn | cDBS::bndSet);

   status += selectChannelFromMap->prepare();

   // select t.*, v.name
   //   from timers t, vdrs v
   //     where t.state in ('P','R','U')     -> 'U' not yet taken by the VDR
   //       and  t.active = 1
   //       and  (t.type <> 'V' or t.type is null)
   //       and  t.action not in ('D','T')   -> requested to be deleted / rejected
   //       and  t.vdruuid = v.uuid

   selectAllTimer = new cDbStatement(timerDb);

   selectAllTimer->build("select ");
   selectAllTimer->setBindPrefix("t.");
   selectAllTimer->bindAllOut();
   selectAllTimer->bind("INSSP", cDBS::bndOut, ", ");
   selectAllTimer->setBindPrefix("v.");
   selectAllTimer->bind(vdrDb, "NAME", cDBS::bndOut, ", ");
   selectAllTimer->build(" from %s t, %s v ", timerDb->TableName(), vdrDb->TableName());
   selectAllTimer->build(" where t.%s in ('P','R','U')", timerDb->getField("STATE")->getDbName());
   selectAllTimer->build(" and t.%s = 1", timerDb->getField("ACTIVE")->getDbName());
   selectAllTimer->build(" and t.%s not in ('D','T')", timerDb->getField("ACTION")->getDbName());
   selectAllTimer->build(" and (t.%s <> '%c' or t.%s is null)",
                         timerDb->getField("TYPE")->getDbName(), ttView,
                         timerDb->getField("TYPE")->getDbName());
   selectAllTimer->build(" and t.VDRUUID = v.UUID");

   status += selectAllTimer->prepare();

   // select *
   //    from timers where
   //     eventid = ? and not ((state = 'D' or action = 'T') and ifnull(info, '') in (infoRechecked, infoEventGone))
   //      and not (ifnull(state, '') = 'E' and ifnull(action, '') = 'F' and ifnull(retrys, 0) <= maxRetrys
   //               and ifnull(source, '') = 'epgd' and ifnull(active, 0) = 1 and day is null)
   //      and not (ifnull(state, '') in ('D','-') and (ifnull(doneid, 0) > 0 or ifnull(autotimerid, 0) > 0)
   //               and not exists (select 1 from timersdone d where d.id = timers.doneid))
   //
   // timers whose create request was refused by the VDR (e.g. the event wasn't loaded yet) must not
   //   be found here, else the retry of createTimer() is never reached. Refused modify and delete requests
   //   have the same state and action, they must not be requested again: the VDR may still have the timer
   //   ('day' is set as soon as a VDR has taken it) or the user has changed or deleted it (source, active)
   //
   // a deleted timer without done entry must not block the event: the user has deleted the entry too,
   //   with the timer or later in the history, to release the broadcast for the search timers. '-' is the
   //   rest of a timer for 'any' VDR, the VDR which took it has its own row. Timers which never had a
   //   done entry (e.g. created without event) aren't released by deleting them, they have no DONEID.
   //   Timers of a search timer always had one, their DONEID was cleared by former versions

   selectRPTimerByEvent = new cDbStatement(timerDb);

   selectRPTimerByEvent->build("select ");
   selectRPTimerByEvent->bindAllOut();
   selectRPTimerByEvent->build(" from %s where ", timerDb->TableName());
   selectRPTimerByEvent->bind("EVENTID", cDBS::bndIn | cDBS::bndSet);
   selectRPTimerByEvent->build(" and not ((%s = '%c' or %s = '%c') and ifnull(%s, '') in ('%s','%s'))",
                               timerDb->getField("STATE")->getDbName(), tsDeleted,
                               timerDb->getField("ACTION")->getDbName(), taReject,
                               timerDb->getField("INFO")->getDbName(), infoRechecked, infoEventGone);
   selectRPTimerByEvent->build(" and not (ifnull(%s, '') = '%c' and ifnull(%s, '') = '%c' and ifnull(%s, 0) <= %d",
                               timerDb->getField("STATE")->getDbName(), tsError,
                               timerDb->getField("ACTION")->getDbName(), taFailed,
                               timerDb->getField("RETRYS")->getDbName(), maxRetrys);
   selectRPTimerByEvent->build(" and ifnull(%s, '') = 'epgd' and ifnull(%s, 0) = 1 and %s is null)",
                               timerDb->getField("SOURCE")->getDbName(),
                               timerDb->getField("ACTIVE")->getDbName(),
                               timerDb->getField("DAY")->getDbName());
   selectRPTimerByEvent->build(" and not (ifnull(%s, '') in ('%c','%c') and (ifnull(%s, 0) > 0 or ifnull(%s, 0) > 0)",
                               timerDb->getField("STATE")->getDbName(), tsDeleted, tsIgnore,
                               timerDb->getField("DONEID")->getDbName(), timerDb->getField("AUTOTIMERID")->getDbName());
   selectRPTimerByEvent->build(" and not exists (select 1 from %s d where d.%s = %s.%s))",
                               timersDoneDb->TableName(), timersDoneDb->getField("ID")->getDbName(),
                               timerDb->TableName(), timerDb->getField("DONEID")->getDbName());
   status += selectRPTimerByEvent->prepare();

   // select t.*
   //    from timers t, useevents e where
   //     e.useid = t.eventid and e.channelid = t.channelid
   //      and t.channelid = ? and e.starttime >= ? - 300 and e.starttime <= ? + 300
   //      and least(e.starttime + e.duration, ? + ?) - greatest(e.starttime, ?) > least(e.duration, ?) div 2
   //      and ifnull(t.state, 'U') in ('P','R','U') and ifnull(t.action, 'A') not in ('D','T')
   //      and ifnull(t.type, 'R') <> 'V'

   selectTimerByAiring = new cDbStatement(timerDb);

   {
      cDbValue* start = useeventsDb->getValue("STARTTIME");
      cDbValue* duration = useeventsDb->getValue("DURATION");
      const char* eStart = useeventsDb->getField("STARTTIME")->getDbName();
      const char* eDuration = useeventsDb->getField("DURATION")->getDbName();

      selectTimerByAiring->build("select ");
      selectTimerByAiring->setBindPrefix("t.");
      selectTimerByAiring->bindAllOut();
      selectTimerByAiring->clrBindPrefix();
      selectTimerByAiring->build(" from %s t, %s e where ", timerDb->TableName(), useeventsDb->TableName());
      selectTimerByAiring->build("e.%s = t.%s and e.%s = t.%s",
                                 useeventsDb->getField("USEID")->getDbName(), timerDb->getField("EVENTID")->getDbName(),
                                 useeventsDb->getField("CHANNELID")->getDbName(), timerDb->getField("CHANNELID")->getDbName());
      selectTimerByAiring->bindTextFree(" and t.channelid = ?", timerDb->getValue("CHANNELID"));
      selectTimerByAiring->build(" and e.%s", eStart);
      selectTimerByAiring->bindTextFree(" >= ? - 300", start);
      selectTimerByAiring->build(" and e.%s", eStart);
      selectTimerByAiring->bindTextFree(" <= ? + 300", start);
      selectTimerByAiring->build(" and least(e.%s + e.%s", eStart, eDuration);
      selectTimerByAiring->bindTextFree(", ?", start);
      selectTimerByAiring->bindTextFree(" + ?)", duration);
      selectTimerByAiring->build(" - greatest(e.%s", eStart);
      selectTimerByAiring->bindTextFree(", ?)", start);
      selectTimerByAiring->build(" > least(e.%s", eDuration);
      selectTimerByAiring->bindTextFree(", ?) div 2", duration);
      selectTimerByAiring->build(" and ifnull(t.%s, '%c') in ('%c','%c','%c') and ifnull(t.%s, '%c') not in ('%c','%c')",
                                 timerDb->getField("STATE")->getDbName(), tsUnknown, tsPending, tsRunning, tsUnknown,
                                 timerDb->getField("ACTION")->getDbName(), taAssumed, taDelete, taReject);
      selectTimerByAiring->build(" and ifnull(t.%s, '%c') <> '%c'",
                                 timerDb->getField("TYPE")->getDbName(), ttRecord, ttView);
   }

   status += selectTimerByAiring->prepare();

   // select *
   //   from timers where
   //     state not in ('D','E')
   //     eventid = ? and channelid = ?

   selectTimerByEventId = new cDbStatement(timerDb);

   selectTimerByEventId->build("select ");
   selectTimerByEventId->bindAllOut();
   selectTimerByEventId->build(" from %s where ", timerDb->TableName());
   selectTimerByEventId->build(" %s not in ('D', 'E')", timerDb->getField("STATE")->getDbName());
   selectTimerByEventId->bind("EVENTID", cDBS::bndIn | cDBS::bndSet, " and ");
   selectTimerByEventId->bind("CHANNELID", cDBS::bndIn | cDBS::bndSet, " and ");

   status += selectTimerByEventId->prepare();

   // select device, bondgroup
   //   from vdrdevices
   //     where vdruuid = ?

   selectVdrDevices = new cDbStatement(vdrDevicesDb);

   selectVdrDevices->build("select ");
   selectVdrDevices->bind("DEVICE", cDBS::bndOut);
   selectVdrDevices->bind("BONDGROUP", cDBS::bndOut, ", ");
   selectVdrDevices->build(" from %s where ", vdrDevicesDb->TableName());
   selectVdrDevices->bind("VDRUUID", cDBS::bndIn | cDBS::bndSet);

   status += selectVdrDevices->prepare();

   // select *
   //   from vdrs

   selectAllVdrs = new cDbStatement(vdrDb);

   selectAllVdrs->build("select ");
   selectAllVdrs->bindAllOut();
   selectAllVdrs->build(" from %s", vdrDb->TableName());

   status += selectAllVdrs->prepare();

   // select channelid, device, transponder, bondkey
   //   from vdrchannels
   //     where vdruuid = ?

   selectVdrChannels = new cDbStatement(vdrChannelsDb);

   selectVdrChannels->build("select ");
   selectVdrChannels->bind("CHANNELID", cDBS::bndOut);
   selectVdrChannels->bind("DEVICE", cDBS::bndOut, ", ");
   selectVdrChannels->bind("TRANSPONDER", cDBS::bndOut, ", ");
   selectVdrChannels->bind("BONDKEY", cDBS::bndOut, ", ");
   selectVdrChannels->build(" from %s where ", vdrChannelsDb->TableName());
   selectVdrChannels->bind("VDRUUID", cDBS::bndIn | cDBS::bndSet);

   status += selectVdrChannels->prepare();

   // select * from timers
   //   where
   //           eventid = ?
   //       and channelid = ?
   //       and vdruuid = ?
   //       and state = ?

   selectFailedTimerByEvent = new cDbStatement(timerDb);

   selectFailedTimerByEvent->build("select ");
   selectFailedTimerByEvent->bindAllOut();
   selectFailedTimerByEvent->build(" from %s where ", timerDb->TableName());
   selectFailedTimerByEvent->bind("EVENTID", cDBS::bndIn | cDBS::bndSet);
   selectFailedTimerByEvent->bind("CHANNELID", cDBS::bndIn | cDBS::bndSet, " and ");
   selectFailedTimerByEvent->bind("VDRUUID", cDBS::bndIn | cDBS::bndSet, " and ");
   selectFailedTimerByEvent->bind("STATE", cDBS::bndIn | cDBS::bndSet, " and ");

   selectFailedTimerByEvent->prepare();

   // select doneid, vdruuid from timers
   //    where state = 'E' and source = 'epgd' and doneid > 0

   selectRefusedCopies = new cDbStatement(timerDb);

   selectRefusedCopies->build("select ");
   selectRefusedCopies->bind("DONEID", cDBS::bndOut);
   selectRefusedCopies->bind("VDRUUID", cDBS::bndOut, ", ");
   selectRefusedCopies->build(" from %s where %s = '%c' and %s = 'epgd' and %s > 0", timerDb->TableName(),
                              timerDb->getField("STATE")->getDbName(), tsError,
                              timerDb->getField("SOURCE")->getDbName(),
                              timerDb->getField("DONEID")->getDbName());

   status += selectRefusedCopies->prepare();

   // timers deleted or switched off by the user, but not the ones deleted by epgd to move them (see infoMoved)
   //
   // select doneid from timers
   //    where doneid > 0 and (state = 'D' or action = 'D' or active = 0) and ifnull(info, '') <> infoMoved

   selectUserDeleted = new cDbStatement(timerDb);

   selectUserDeleted->build("select ");
   selectUserDeleted->bind("DONEID", cDBS::bndOut);
   selectUserDeleted->build(" from %s where %s > 0 and (%s = '%c' or %s = '%c' or %s = 0) and ifnull(%s, '') <> '%s'", timerDb->TableName(),
                            timerDb->getField("DONEID")->getDbName(),
                            timerDb->getField("STATE")->getDbName(), tsDeleted,
                            timerDb->getField("ACTION")->getDbName(), taDelete,
                            timerDb->getField("ACTIVE")->getDbName(),
                            timerDb->getField("INFO")->getDbName(), infoMoved);

   status += selectUserDeleted->prepare();

   // copies 'c' whose timer is gone or switched off, no other timer of the done entry is left:
   //   'o', the previous one, was deleted by the user, rejected (event no longer in the EPG) or switched
   //   off, or the broadcast has started without that the VDR of the copy has taken it.
   //   Skipped as 'o' are refused copies and the timers deleted by epgd to move them
   //
   // select c.id, c.vdruuid, c.doneid, c.action from timers c, timers o
   //    where o.doneid = c.doneid
   //      and o.id = (select max(x.id) from timers x where x.doneid = c.doneid and x.id < c.id
   //                     and x.state <> 'E' and ifnull(x.info, '') <> infoMoved)
   //      and c.doneid > 0 and c.source = 'epgd' and c.active = 1
   //      and c.state in ('P','U') and c.action not in ('D','T')
   //      and ((c.action = 'C' and c.evtstarttime < unix_timestamp())
   //           or ((o.state = 'D' or o.action in ('D','T') or o.active = 0)
   //               and not exists (select 1 from timers l where l.doneid = c.doneid and l.id <> c.id
   //                                  and l.active = 1 and l.state in ('P','R','U') and l.action not in ('D','T'))))

   {
      const char* table = timerDb->TableName();
      const char* id = timerDb->getField("ID")->getDbName();
      const char* doneid = timerDb->getField("DONEID")->getDbName();
      const char* state = timerDb->getField("STATE")->getDbName();
      const char* action = timerDb->getField("ACTION")->getDbName();
      const char* active = timerDb->getField("ACTIVE")->getDbName();

      selectCancelledCopies = new cDbStatement(timerDb);

      selectCancelledCopies->build("select ");
      selectCancelledCopies->setBindPrefix("c.");
      selectCancelledCopies->bind("ID", cDBS::bndOut);
      selectCancelledCopies->bind("VDRUUID", cDBS::bndOut, ", ");
      selectCancelledCopies->bind("DONEID", cDBS::bndOut, ", ");
      selectCancelledCopies->bind("ACTION", cDBS::bndOut, ", ");
      selectCancelledCopies->clrBindPrefix();
      selectCancelledCopies->build(" from %s c, %s o where o.%s = c.%s", table, table, doneid, doneid);
      selectCancelledCopies->build(" and o.%s = (select max(x.%s) from %s x where x.%s = c.%s and x.%s < c.%s", id, id, table, doneid, doneid, id, id);
      selectCancelledCopies->build(" and x.%s <> '%c' and ifnull(x.%s, '') <> '%s')", state, tsError,
                                   timerDb->getField("INFO")->getDbName(), infoMoved);
      selectCancelledCopies->build(" and c.%s > 0 and c.%s = 'epgd' and c.%s = 1", doneid,
                                   timerDb->getField("SOURCE")->getDbName(), active);
      selectCancelledCopies->build(" and c.%s in ('P','U') and c.%s not in ('D','T')", state, action);
      selectCancelledCopies->build(" and ((c.%s = 'C' and c.%s < unix_timestamp())", action,
                                   timerDb->getField("EVTSTARTTIME")->getDbName());
      selectCancelledCopies->build(" or ((o.%s = 'D' or o.%s in ('D','T') or o.%s = 0)", state, action, active);
      selectCancelledCopies->build(" and not exists (select 1 from %s l where l.%s = c.%s and l.%s <> c.%s", table, doneid, doneid, id, id);
      selectCancelledCopies->build(" and l.%s = 1 and l.%s in ('P','R','U') and l.%s not in ('D','T'))))", active, state, action);

      status += selectCancelledCopies->prepare();
   }

   // select *
   //    from eventsviewplain  where
   //        useid = ?

   selectEvent = new cDbStatement(useeventsDb);

   selectEvent->build("select ");
   selectEvent->bindAllOut();
   selectEvent->build(" from eventsviewplain where ");
   selectEvent->bind("USEID",  cDBS::bndIn | cDBS::bndSet);

   status += selectEvent->prepare();

   // select cnt_useid from useevents
   //   where cnt_channelid = ? and cnt_masterid = ?
   //     and cnt_source = 'vdr' and cnt_updflg in (<visible>)

   selectEventByFormerId = new cDbStatement(useeventsDb);

   selectEventByFormerId->build("select ");
   selectEventByFormerId->bind("USEID", cDBS::bndOut);
   selectEventByFormerId->build(" from %s where ", useeventsDb->TableName());
   selectEventByFormerId->bind("CHANNELID", cDBS::bndIn | cDBS::bndSet);
   selectEventByFormerId->bind("MASTERID", cDBS::bndIn | cDBS::bndSet, " and ");
   selectEventByFormerId->build(" and %s = 'vdr' and %s in (%s)",
                                useeventsDb->getField("CNTSOURCE")->getDbName(),
                                useeventsDb->getField("UPDFLG")->getDbName(),
                                cEventState::getVisible());

   status += selectEventByFormerId->prepare();

   // select * from eventsviewplain
   //   where cnt_channelid = ?
   //     and cnt_starttime >= ? and cnt_starttime <= ?

   selectEventByChannelTime = new cDbStatement(useeventsDb);

   selectEventByChannelTime->build("select ");
   selectEventByChannelTime->bindAllOut();
   selectEventByChannelTime->build(" from eventsviewplain where ");
   selectEventByChannelTime->bind("CHANNELID", cDBS::bndIn | cDBS::bndSet);
   selectEventByChannelTime->bindCmp(0, "STARTTIME", &startValue, ">=", " and ");
   selectEventByChannelTime->bindCmp(0, "STARTTIME", &endValue, "<=", " and ");

   status += selectEventByChannelTime->prepare();

   // ----------

   if (status != success)
   {
      tell("Error: At least %d statements not prepared successfully", status*-1);
      return status;
   }

   return success;
}

int cSearchTimer::exitDb()
{
   if (connection)
   {
      delete selectActiveSearchtimers;  selectActiveSearchtimers = 0;
      delete selectSearchtimerMaxModSp; selectSearchtimerMaxModSp = 0;
      delete selectDoneTimer;           selectDoneTimer = 0;
      delete selectChannelFromMap;      selectChannelFromMap = 0;
      delete selectAllTimer;            selectAllTimer = 0;
      delete selectVdrDevices;          selectVdrDevices = 0;
      delete selectAllVdrs;             selectAllVdrs = 0;
      delete selectVdrChannels;         selectVdrChannels = 0;
      delete selectRPTimerByEvent;      selectRPTimerByEvent = 0;
      delete selectTimerByAiring;       selectTimerByAiring = 0;
      delete selectTimerByEventId;      selectTimerByEventId = 0;
      delete selectFailedTimerByEvent;  selectFailedTimerByEvent = 0;
      delete selectRefusedCopies;       selectRefusedCopies = 0;
      delete selectUserDeleted;         selectUserDeleted = 0;
      delete selectCancelledCopies;     selectCancelledCopies = 0;
      delete selectSearchTimerByName;   selectSearchTimerByName = 0;
      delete selectSearchTimerById;     selectSearchTimerById = 0;
      delete selectEvent;               selectEvent = 0;
      delete selectEventByFormerId;     selectEventByFormerId = 0;
      delete selectEventByChannelTime;  selectEventByChannelTime = 0;

      delete mapDb;                     mapDb = 0;
      delete useeventsDb;               useeventsDb = 0;
      delete searchtimerDb;             searchtimerDb = 0;
      delete timerDb;                   timerDb = 0;
      delete timersDoneDb;              timersDoneDb = 0;
      delete timersDoneRulesDb;         timersDoneRulesDb = 0;
      delete vdrDb;                     vdrDb = 0;
      delete vdrDevicesDb;              vdrDevicesDb = 0;
      delete vdrChannelsDb;             vdrChannelsDb = 0;

      delete connection;                connection = 0;
   }

   return success;
}

//***************************************************************************
// Check Connection
//***************************************************************************

int cSearchTimer::checkConnection()
{
   static int retry = 0;

   // check connection

   if (!dbConnected(yes))
   {
      // try to connect

      tell(eloWarning, "Trying to re-connect to database!");
      retry++;

      if (initDb() != success)
      {
         tell(eloWarning, "Retry #%d failed!", retry);
         exitDb();

         return fail;
      }

      retry = 0;
      tell(eloWarning, "Connection established successfull!");
   }

   return success;
}

//***************************************************************************
// Any Search Timer Modified
//***************************************************************************

int cSearchTimer::modified()
{
   int modsp = 0;

   if (selectSearchtimerMaxModSp->find())
      modsp = searchtimerDb->getIntValue("MODSP");

   selectSearchtimerMaxModSp->freeResult();

   return modsp && modsp > lastSearchTimerUpdate;
}

//***************************************************************************
// Prepare Search Statement
//***************************************************************************

cDbStatement* cSearchTimer::prepareSearchStatement(cDbRow* searchTimer, long useid)
{
   cDbTable* db = useeventsDb;

   cDbStatement* select = new cDbStatement(db);

   const char* searchOp = "=";
   const char* expression = searchTimer->getStrValue("EXPRESSION");
   const char* expression1 = searchTimer->getStrValue("EXPRESSION1");
   const char* episodepartname = searchTimer->getStrValue("EPISODENAME");
   const char* season = searchTimer->getStrValue("SEASON");
   const char* seasonpart = searchTimer->getStrValue("SEASONPART");
   const char* category = searchTimer->getStrValue("CATEGORY");
   const char* genre = searchTimer->getStrValue("GENRE");
   const char* tipp = searchTimer->getStrValue("TIPP");
   const char* year = searchTimer->getStrValue("YEAR");
   const char* chformat = searchTimer->getStrValue("CHFORMAT");

   int noepgmatch = searchTimer->getIntValue("NOEPGMATCH");
   int searchmode = searchTimer->getIntValue("SEARCHMODE");
   int searchfields = searchTimer->getIntValue("SEARCHFIELDS");
   int searchfields1 = searchTimer->getIntValue("SEARCHFIELDS1");
   int casesensitiv = searchTimer->getIntValue("CASESENSITIV");
   int durationMin = searchTimer->getIntValue("DURATIONMIN");
   int durationMax = searchTimer->getIntValue("DURATIONMAX");
   int weekdays = searchTimer->getValue("WEEKDAYS")->isNull() ? (int)na : searchTimer->getIntValue("WEEKDAYS");

   switch (searchmode)
   {
      case smExact:      searchOp = casesensitiv ? "= BINARY"      : "=";      break;
      case smRegexp:     searchOp = casesensitiv ? "regexp BINARY" : "regexp"; break;
      case smLike:       searchOp = casesensitiv ? "like BINARY"   : "like";   break;
      case smContained:  searchOp = casesensitiv ? "like BINARY"   : "like";   break;
      case smPcreRegexp: searchOp = casesensitiv ? "rlike BINARY"  : "rlike";  break;
   }

   select->build("select ");
   select->bindAllOut();
   select->setBindPrefix("c.");
   select->bind(mapDb, "FORMAT", cDBS::bndOut, ", ");
   select->clrBindPrefix();
   select->build(" from eventsviewplain e, (select channelid, max(channelname) channelname, max(format) format, min(ord) ord, max(visible) visible from %s group by channelid) c where ",
                 mapDb->TableName());
   select->build("e.%s = c.%s",
                         db->getField("CHANNELID")->getDbName(),
                         mapDb->getField("CHANNELID")->getDbName());
   select->build(" and e.updflg in (%s)", cEventState::getVisible());
   select->build(" and e.cnt_starttime >= unix_timestamp()-120");  // not more than 2 minutes running

   if (useid)
      select->build(" and e.%s = %ld", db->getField("USEID")->getDbName(), useid);

   // expression / searchfields

   if (!isEmpty(expression) && strcmp(expression, "%") != 0 && strcmp(expression, "%%") != 0 && searchfields)
   {
      select->build(" and (");

      for (int i = 0, n = 0; searchField[i]; i++)
      {
         if (!db->getField(searchFieldName[i]))
            tell("Fatal: Search field '%s' not known!", searchFieldName[i]);

         else if (searchfields & searchField[i])
         {
            select->build("%s(%s %s '%s%s%s')", n++ ? " or " : "",
                          db->getField(searchFieldName[i])->getDbName(),
                          searchOp,
                          searchmode == smContained ? "%" : "",
                          connection->escapeSqlString(expression).c_str(),
                          searchmode == smContained ? "%" : "");
         }
      }

      select->build(")");
   }

   // expression1/searchfields1 (optional second expression)

   if (!isEmpty(expression1) && strcmp(expression1, "%") != 0 && strcmp(expression1, "%%") != 0 && searchfields1)
   {
      select->build(" and (");

      for (int i = 0, n = 0; searchField[i]; i++)
      {
         if (!db->getField(searchFieldName[i]))
            tell("Fatal: Search field '%s' not known!", searchFieldName[i]);

         else if (searchfields1 & searchField[i])
         {
            select->build("%s(%s %s '%s%s%s')", n++ ? " or " : "",
                          db->getField(searchFieldName[i])->getDbName(),
                          searchOp,
                          searchmode == smContained ? "%" : "",
                          connection->escapeSqlString(expression1).c_str(),
                          searchmode == smContained ? "%" : "");
         }
      }

      select->build(")");
   }

   // Channel Format (CHFORMAT)

   if (!isEmpty(chformat))
   {
      std::string format;

      format = "'" + strReplace(",", "','", chformat) + "'";

      select->build(" and (");

      select->build(" c.%s in (%s) ",
                    mapDb->getField("FORMAT")->getDbName(),
                    format.c_str());

      select->build(")");
  }

   // Kategorie 'Spielfilm','Serie' (CATEGORY)

   if (!isEmpty(category))
   {
      select->build(" and (");

      if (noepgmatch)
         select->build("%s is null or ", db->getField("CATEGORY")->getDbName());

      select->build(" %s in (%s) ",
                    db->getField("CATEGORY")->getDbName(),
                    category);

      select->build(")");
   }

   // Genre 'Krimi','Action' (GENRE)

   if (!isEmpty(genre))
   {
      select->build(" and (");

      if (noepgmatch)
         select->build("%s is null or ", db->getField("GENRE")->getDbName());

      select->build(" %s in (%s) ", db->getField("GENRE")->getDbName(), genre);
      select->build(")");
   }

   // Tipp (TIPP)

   if (!isEmpty(tipp))
   {
      select->build(" and (");

      if (noepgmatch)
         select->build("%s is null or ", db->getField("TIPP")->getDbName());

      select->build(" %s in (%s) ", db->getField("TIPP")->getDbName(), tipp);
      select->build(")");
   }

   // Serien Titel (EPISODEPARTNAME)

   if (!isEmpty(episodepartname))
   {
      select->build(" and (");

      select->build(" %s = BINARY '%s' or (%s is null and %s = BINARY '%s')",
                    db->getField("EPISODEPARTNAME")->getDbName(),
                    connection->escapeSqlString(episodepartname).c_str(),
                    db->getField("EPISODEPARTNAME")->getDbName(),
                    db->getField("SHORTTEXT")->getDbName(),
                    connection->escapeSqlString(episodepartname).c_str());
      select->build(")");
   }

   // Staffel like 3-5 (SEASON)

   if (!isEmpty(season))
   {
      select->build(" and (");

      if (noepgmatch)
         select->build("%s is null or ", db->getField("EPISODESEASON")->getDbName());

      select->build(" %s between %d and %d ",
                    db->getField("EPISODESEASON")->getDbName(),
                    rangeFrom(season), rangeTo(season));

      select->build(")");
   }

   // Staffelfolge (SEASONPART)

   if (!isEmpty(seasonpart))
   {
      select->build(" and (");

      if (noepgmatch)
         select->build("%s is null or ", db->getField("EPISODEPART")->getDbName());

      select->build(" %s between %d and %d ",
                    db->getField("EPISODEPART")->getDbName(),
                    rangeFrom(seasonpart), rangeTo(seasonpart));

      select->build(")");
   }

   // Jahr (YEAR)

   if (!isEmpty(year))
   {
      select->build(" and (");

      if (noepgmatch)
         select->build("%s is null or ", db->getField("YEAR")->getDbName());

      select->build(" %s between %d and %d ",
                    db->getField("YEAR")->getDbName(),
                    rangeFrom(year), rangeTo(year));

      select->build(")");
   }

   // duration [min], the limits are included

   if (durationMin > 0)
      select->build(" and e.%s >= %d", db->getField("DURATION")->getDbName(), durationMin * tmeSecondsPerMinute);

   if (durationMax > 0)
      select->build(" and e.%s < %d", db->getField("DURATION")->getDbName(), (durationMax+1) * tmeSecondsPerMinute);

   if (weekdays > 0)
   {
      select->build(" and ");
      select->build("(%d & (1 << weekday(from_unixtime(%s)))) <> 0",
                    weekdays, db->getField("STARTTIME")->getDbName());
   }

   select->build(" order by e.cnt_starttime, c.ord");

   if (select->prepare() != success)
   {
      delete select;
      select = 0;
      tell("Error: AUTOTIMER: Prepare of statement for searchtimer failed, skipping");
      return 0;
   }

   const char* p = strstr(select->asText(), " from ");

   tell(eloSearch, "AUTOTIMER: Search statement [%s;]", p ? p : select->asText());

   return select;
}

//***************************************************************************
// Check Timers
//    - check existing, pending timers against epg
//    - check existing, pending timers against searchtimers
//***************************************************************************

int cSearchTimer::checkTimers()
{
   recheckRejected = 0;

   tell(eloSearch, "Checking timers against actual epg and searchtimer settings");

   if (checkConnection() != success)
      return 0;

   // first remove all timers which are no longer valid, only the remaining ones
   //   count as 'planned' for the check of the history

   int count = checkTimers(rsMatching);

   count += checkTimers(rsHistory);

   tell(eloSearch, "Timers check done");

   return count + recheckRejected;
}

int cSearchTimer::checkTimers(RecheckStep step)
{
   int count = 0;

   timerDb->clear();
   vdrDb->clear();

   for (int f = selectAllTimer->find(); f; f = selectAllTimer->fetch())
   {
      long aid = na;
      int namingmode = timerDb->getIntValue("NAMINGMODE");
      const char* tmplExpression = timerDb->getStrValue("TEMPLATE");

      // check only active and pending timers with eventid

      if (!timerDb->getIntValue("ACTIVE") || !timerDb->hasCharValue("STATE", tsPending) || !timerDb->getIntValue("EVENTID"))
         continue;

      if (timerDb->hasValue("SOURCE", "epgs"))   // 'epgs' => epgsearch plugin
         continue;

      // -------------------
      // lookups

      if (timerDb->getIntValue("AUTOTIMERID"))
      {
         searchtimerDb->clear();
         searchtimerDb->setValue("ID", timerDb->getIntValue("AUTOTIMERID"));

         if (selectSearchTimerById->find())
         {
            aid = searchtimerDb->getIntValue("ID");
            namingmode = searchtimerDb->getIntValue("NAMINGMODE");
            tmplExpression = timerDb->getStrValue("TEMPLATE");
         }
      }

      tell(eloDetail, "Checking timer(%ld) of event (%ld) against EPG",
           timerDb->getIntValue("ID"), timerDb->getIntValue("EVENTID"));

      useeventsDb->clear();
      useeventsDb->setValue("USEID", timerDb->getIntValue("EVENTID"));

      int found = selectEvent->find();

      // the DVB event got an other id by the merge with an external one, the former id is still its master id.
      //   Look for it first, the broadcast may have been moved in the meantime (overrun, special broadcast)

      if (!found)
      {
         long eventId = timerDb->getIntValue("EVENTID");
         long useId = 0;

         selectEvent->freeResult();

         useeventsDb->clear();
         useeventsDb->setValue("CHANNELID", timerDb->getStrValue("CHANNELID"));
         useeventsDb->setValue("MASTERID", eventId);

         if (selectEventByFormerId->find())
            useId = useeventsDb->getIntValue("USEID");

         selectEventByFormerId->freeResult();

         useeventsDb->clear();
         useeventsDb->setValue("USEID", useId ? useId : eventId);

         if (useId && (found = selectEvent->find()))
         {
            tell(eloInfo, "Info: Event (%ld) of timer (%ld) is now event (%ld) '%s'",
                 eventId, timerDb->getIntValue("ID"), useId, useeventsDb->getStrValue("TITLE"));

            timerDb->setValue("EVENTID", useId);
            timerDb->update();
         }
      }

      // VDR may have assigned the timer to an other event with the same start time
      // (e.g. one of the DVB EIT) and reported its event id -> lookup by channel and start time

      if (!found && !timerDb->getValue("EVTSTARTTIME")->isEmpty())
      {
         selectEvent->freeResult();

         useeventsDb->clear();
         useeventsDb->setValue("CHANNELID", timerDb->getStrValue("CHANNELID"));
         startValue.setValue(timerDb->getIntValue("EVTSTARTTIME") - 5 * tmeSecondsPerMinute);
         endValue.setValue(timerDb->getIntValue("EVTSTARTTIME") + 5 * tmeSecondsPerMinute);

         if ((found = selectEventByChannelTime->find()))
         {
            tell(eloInfo, "Info: Event (%ld) of timer (%ld) not found, using event (%ld) '%s' on same channel and start time",
                 timerDb->getIntValue("EVENTID"), timerDb->getIntValue("ID"),
                 useeventsDb->getIntValue("USEID"), useeventsDb->getStrValue("TITLE"));

            timerDb->setValue("EVENTID", useeventsDb->getIntValue("USEID"));
            timerDb->update();
         }

         selectEventByChannelTime->freeResult();
      }

      if (!found)
      {
         if (aid != na)
         {
            // the provider may have moved the broadcast (new event id, other start time),
            //   remember the timer, reportRejectedTimers() tells after the search timer run
            //   if it's replaced by a new one

            RejectedTimer rejected;

            rejected.timerId = timerDb->getIntValue("ID");
            rejected.eventId = timerDb->getIntValue("EVENTID");
            rejected.autotimerId = aid;
            rejected.autotimerName = searchtimerDb->getStrValue("NAME");
            rejected.file = timerDb->getStrValue("FILE");
            rejected.vdrUuid = timerDb->getStrValue("VDRUUID");
            rejected.source = timerDb->getStrValue("SOURCE");

            // reject the done entry to permit the search timer to create the timer for the
            //   moved event in this run already

            if (!timerDb->getValue("DONEID")->isNull())
            {
               timersDoneDb->clear();
               timersDoneDb->setValue("ID", timerDb->getIntValue("DONEID"));

               if (timersDoneDb->find())
               {
                  rejected.compTitle = timersDoneDb->getStrValue("COMPTITLE");
                  rejected.compShortText = timersDoneDb->getStrValue("COMPSHORTTEXT");

                  rejectDone(("Event (" + std::to_string(timerDb->getIntValue("EVENTID")) + ") no longer in the EPG (moved or cancelled), timer ("
                              + std::to_string(timerDb->getIntValue("ID")) + ") of search timer (" + std::to_string(aid) + ") removed").c_str());
               }

               timersDoneDb->reset();
            }

            rejectedTimers.push_back(rejected);
            tell(eloInfo, "Info: Event (%ld) of timer (%ld) '%s' no longer in the EPG, removing timer",
                 rejected.eventId, rejected.timerId, rejected.file.c_str());

            // the event may return with the same id, then this timer must not block a new one

            timerDb->setValue("INFO", infoEventGone);
            modifyTimer(timerDb, taReject);
            count++;
         }
         else
         {
            int warningCount = timerDb->getIntValue("WRNCOUNT");

            if (!warningCount)
            {
               warningCount++;
               parent->message(0, 'W', "EPGD: Timer action", "Event (%ld) '%s' of timer (%ld) '%s' not found."
                               "It's a manual timer, take your own solution!",
                               timerDb->getIntValue("EVENTID"), useeventsDb->getStrValue("TITLE"),
                               timerDb->getIntValue("ID"), timerDb->getStrValue("FILE"));

               timerDb->setValue("WRNCOUNT", warningCount);
               timerDb->update();
            }
         }

         continue;
      }

      if ((aid != na && recheckTimer(step)) || step == rsMatching)
         continue;

      // ------------------------
      // work - check timer data

      // Check Start Time

      if (!timerDb->hasValue("EVTSTARTTIME", useeventsDb->getIntValue("STARTTIME")))
      {
         // if difference < 2 minutes adjust silent

         if (std::abs(timerDb->getIntValue("EVTSTARTTIME") - useeventsDb->getIntValue("STARTTIME")) > 2*tmeSecondsPerMinute)
            parent->message(0, 'I', "EPGD: Timer action", "Info: Starttime of event (%ld) '%s' changed from '%s' to '%s', updating timer (%ld)",
                            timerDb->getIntValue("EVENTID"), useeventsDb->getStrValue("TITLE"),
                            l2pTime(timerDb->getIntValue("EVTSTARTTIME")).c_str(), l2pTime(useeventsDb->getIntValue("STARTTIME")).c_str(),
                            timerDb->getIntValue("ID"));

         modifyTimer(timerDb, timerDb->hasCharValue("ACTION", taCreate) ? taCreate : taAdjust);
         count++;
      }

      // Check recording name

      if (namingmode != tnmDefault)
      {
         // execute python - calc recording name
         //   an empty result (e.g. template '%shorttext%' and event without short text) is ignored like
         //   on timer creation - otherwise FILE is cleared on every check and epg2vdr prepends the
         //   directory again to the file of the VDR timer, the name grows endlessly

         if (ptyRecName->execute(useeventsDb, namingmode, tmplExpression) == success
             && !isEmpty(ptyRecName->getResult()))
         {
            if (!isSameTimerName(timerDb->getStrValue("FILE"), ptyRecName->getResult()))
            {
               parent->message(0, 'I', "EPGD: Timer action", "Calculated name of event (%ld) changed from '%s' to '%s', updating timer (%ld)!",
                               timerDb->getIntValue("EVENTID"), timerDb->getStrValue("FILE"),
                               ptyRecName->getResult(), timerDb->getIntValue("ID"));

               timerDb->setValue("FILE", ptyRecName->getResult());
               modifyTimer(timerDb, timerDb->hasCharValue("ACTION", taCreate) ? taCreate : taModify);
               count++;
            }
         }
      }

      selectEvent->freeResult();
      selectSearchTimerById->freeResult();
   }

   selectAllTimer->freeResult();

   return count;
}

//***************************************************************************
// Recheck Timer
//  - the EPG data may have changed since the timer was created, the shorttext for example is
//    often added later. Remove the timer if
//     - its event no longer matches the search timer
//     - the shorttext was unknown and the episode is already recorded or planned. If only an existing
//       shorttext has changed the timer stays, some providers replace it by a general text shortly
//       before the broadcast
//  - called by checkTimers(), returns true if nothing is left to do for the timer (removed or
//    changed by an other one)
//***************************************************************************

bool cSearchTimer::recheckTimer(RecheckStep step)
{
   if (!searchtimerDb->getIntValue("ACTIVE") || useeventsDb->getIntValue("STARTTIME") < time(0) + recheckMinTime)
      return false;

   const bool byEpgd = timerDb->hasValue("SOURCE", "epgd");     // else created or changed by the user
   const int repeatFields = searchtimerDb->getIntValue("REPEATFIELDS");
   const long doneid = timerDb->getIntValue("DONEID");

   // the timer is just moved to an other VDR, wait until only one is left

   if (doneid && isDoneShared(doneid, timerDb->getIntValue("ID")))
      return false;

   if (step == rsMatching)
      return byEpgd && !isMatching() && rejectRechecked("Event no longer matches the search timer");

   if (!doneid || !(repeatFields & sfFolge) || useeventsDb->getValue("COMPSHORTTEXT")->isEmpty())
      return false;

   timersDoneDb->clear();
   timersDoneDb->setValue("ID", doneid);

   // the timer of the user may be assigned to an other event at the same time (see checkTimers()),
   //   don't store its texts at the done entry

   bool known = timersDoneDb->find() && timersDoneDb->getValue("COMPSHORTTEXT")->isEmpty()
      && (timersDoneDb->hasCharValue("STATE", tdsTimerCreated) || timersDoneDb->hasCharValue("STATE", tdsTimerRequested))
      && (byEpgd || timersDoneDb->hasValue("COMPTITLE", useeventsDb->getStrValue("COMPTITLE")));

   if (known)
   {
      // needed to detect the repeats of this broadcast

      setDoneTexts();
      timersDoneDb->update();
   }

   timersDoneDb->reset();

   return known && byEpgd && isAlreadyDone(repeatFields, nullptr, yes, doneid)
      && rejectRechecked("Already recorded or planned, the shorttext was unknown when the timer was created");
}

//***************************************************************************
// Reject Rechecked
//  - remove the timer (current row of timerDb), returns true if nothing is left to do for it
//***************************************************************************

bool cSearchTimer::rejectRechecked(std::string reason)
{
   const long id = timerDb->getIntValue("ID");
   const long eventid = timerDb->getIntValue("EVENTID");
   const long doneid = timerDb->getIntValue("DONEID");
   const std::string uuid = timerDb->getStrValue("VDRUUID");
   const std::string action = timerDb->getStrValue("ACTION");

   // read it again, the user or the VDR may have changed it since the start of the check.
   //   Then decide with the next run

   timerDb->clear();
   timerDb->setValue("ID", id);
   timerDb->setValue("VDRUUID", uuid.c_str());

   if (!timerDb->find() || !timerDb->getIntValue("ACTIVE") || !timerDb->hasCharValue("STATE", tsPending)
       || !timerDb->hasValue("SOURCE", "epgd") || !timerDb->hasValue("ACTION", action.c_str())
       || timerDb->getIntValue("EVENTID") != eventid || timerDb->getIntValue("DONEID") != doneid)
      return true;

   reason += ", timer (" + std::to_string(id) + ") of search timer (" + std::to_string(searchtimerDb->getIntValue("ID")) + ") removed";

   tell(eloInfo, "Info: '%s' at %s: %s", timerDb->getStrValue("FILE"),
        l2pTime(useeventsDb->getIntValue("STARTTIME")).c_str(), reason.c_str());

   if (doneid)
   {
      timersDoneDb->clear();
      timersDoneDb->setValue("ID", doneid);

      if (timersDoneDb->find())
         rejectDone(reason.c_str());

      timersDoneDb->reset();
   }

   timerDb->setValue("INFO", infoRechecked);
   modifyTimer(timerDb, taReject);
   recheckRejected++;

   return true;
}

//***************************************************************************
// Is Matching
//  - does the event (useeventsDb) match the search timer (searchtimerDb)?
//  - 'yes' if this can't be checked, a timer must not be removed due to an error
//***************************************************************************

bool cSearchTimer::isMatching()
{
   // the channelmap is empty while it's loaded and a VDR may not know a channel temporarily

   mapDb->clear();
   mapDb->setValue("CHANNELID", useeventsDb->getStrValue("CHANNELID"));

   const bool known = selectChannelFromMap->find() && mapDb->getIntValue("UNKNOWNATVDR") <= 0;

   selectChannelFromMap->freeResult();
   mapDb->reset();

   if (!known)
      return true;

   if (!matchCriterias(searchtimerDb->getRow(), useeventsDb->getRow()))
      return false;

   std::unique_ptr<cDbStatement> select(prepareSearchStatement(searchtimerDb->getRow(), useeventsDb->getIntValue("USEID")));

   if (!select || select->execute() != success)
      return true;

   const bool matching = select->getAffected() > 0;

   select->freeResult();

   return matching;
}

//***************************************************************************
// Living Timer
//  - condition for a timer which is planned or recording (state NULL: changed, not yet taken by the VDR).
//    Not for switch timers and planned ones whose broadcast is over (the VDR was off)
//***************************************************************************

std::string cSearchTimer::livingTimer(const char* alias)
{
   auto col = [&](const char* name) { return std::string(alias) + "." + timerDb->getField(name)->getDbName(); };

   return col("ACTIVE") + " = 1 and ifnull(" + col("STATE") + ", 'U') in ('P','R','U') and ifnull(" + col("ACTION") + ", 'A') not in ('D','T')"
      + " and ifnull(" + col("TYPE") + ", '" + (char)ttRecord + "') <> '" + (char)ttView + "'"
      + " and (" + col("STATE") + " = 'R' or ifnull(" + col("EVTSTARTTIME") + ", 0) = 0"
      + " or " + col("EVTSTARTTIME") + " > unix_timestamp() - " + std::to_string(recheckMinTime) + ")";
}

//***************************************************************************
// Is Done Shared
//  - is the done entry also used by an other planned timer? 'yes' if this can't be checked
//***************************************************************************

bool cSearchTimer::isDoneShared(long doneid, long timerid)
{
   int count {0};
   const std::string where = std::string(timerDb->getField("DONEID")->getDbName()) + " = " + std::to_string(doneid)
      + " and " + timerDb->getField("ID")->getDbName() + " <> " + std::to_string(timerid)
      + " and " + livingTimer(timerDb->TableName());

   return timerDb->countWhere(where.c_str(), count) != success || count > 0;
}

//***************************************************************************
// Reject Done
//  - mark the done entry (current row of timersDoneDb) as 'J'rejected right now, not first by the VDR.
//    So the search timer can create an other timer for the episode in this run already
//  - 'info' is shown in the timer history
//***************************************************************************

bool cSearchTimer::rejectDone(const char* info)
{
   if (!timersDoneDb->hasCharValue("STATE", tdsTimerDeleted))
      timersDoneDb->setCharValue("STATE", tdsTimerRejected);

   timersDoneDb->setValue("INFO", info);

   return timersDoneDb->update() == success;
}

//***************************************************************************
// Set Done Texts
//  - of the event (useeventsDb) at the current row of timersDoneDb
//***************************************************************************

void cSearchTimer::setDoneTexts()
{
   timersDoneDb->setValue("TITLE", useeventsDb->getStrValue("TITLE"));
   timersDoneDb->setValue("COMPTITLE", useeventsDb->getStrValue("COMPTITLE"));

   if (!useeventsDb->getValue("SHORTTEXT")->isEmpty())
      timersDoneDb->setValue("SHORTTEXT", useeventsDb->getStrValue("SHORTTEXT"));
   if (!useeventsDb->getValue("COMPSHORTTEXT")->isEmpty())
      timersDoneDb->setValue("COMPSHORTTEXT", useeventsDb->getStrValue("COMPSHORTTEXT"));

   if (!useeventsDb->getValue("LONGDESCRIPTION")->isEmpty())
      timersDoneDb->setValue("LONGDESCRIPTION", useeventsDb->getStrValue("LONGDESCRIPTION"));
   if (!useeventsDb->getValue("COMPLONGDESCRIPTION")->isEmpty())
      timersDoneDb->setValue("COMPLONGDESCRIPTION", useeventsDb->getStrValue("COMPLONGDESCRIPTION"));

   if (!useeventsDb->getValue("EPISODECOMPNAME")->isEmpty())
      timersDoneDb->setValue("EPISODECOMPNAME", useeventsDb->getStrValue("EPISODECOMPNAME"));
   if (!useeventsDb->getValue("EPISODECOMPSHORTNAME")->isEmpty())
      timersDoneDb->setValue("EPISODECOMPSHORTNAME", useeventsDb->getStrValue("EPISODECOMPSHORTNAME"));

   if (!useeventsDb->getValue("EPISODECOMPPARTNAME")->isEmpty())
      timersDoneDb->setValue("EPISODECOMPPARTNAME", useeventsDb->getStrValue("EPISODECOMPPARTNAME"));
   if (!useeventsDb->getValue("EPISODELANG")->isEmpty())
      timersDoneDb->setValue("EPISODELANG", useeventsDb->getStrValue("EPISODELANG"));
   if (!useeventsDb->getValue("EPISODESEASON")->isEmpty())
      timersDoneDb->setValue("EPISODESEASON", useeventsDb->getIntValue("EPISODESEASON"));
   if (!useeventsDb->getValue("EPISODEPART")->isEmpty())
      timersDoneDb->setValue("EPISODEPART", useeventsDb->getIntValue("EPISODEPART"));
}

//***************************************************************************
// Modify Timer
//***************************************************************************

int cSearchTimer::modifyTimer(cDbTable* timerDb, TimerAction action)
{
   // create a 'M'odify request ...

   timerDb->setCharValue("ACTION", action);
   timerDb->getValue("STATE")->setNull();
   timerDb->update();

   tell(eloSearch, "Created '%s' request for timer (%ld) at vdr '%s'",
        toName(action), timerDb->getIntValue("ID"), timerDb->getStrValue("VDRUUID"));

   // triggerVdrs("TIMERJOB", timerDb->getStrValue("VDRUUID"));

   return success;
}

//***************************************************************************
// Has Timer Of Airing
//  - is there a planned or running timer for the broadcast of the event (useeventsDb), but assigned to
//    an other event? The events of two sources (e.g. DVB and an external one) for the same broadcast
//    have different ids and often different texts, they are visible side by side until they are merged
//  - same broadcast: about the same start time and they overlap by more than half of the shorter one.
//    The start time alone would also match the previous or next one of short broadcasts
//***************************************************************************

bool cSearchTimer::hasTimerOfAiring()
{
   timerDb->clear();
   timerDb->setValue("CHANNELID", useeventsDb->getStrValue("CHANNELID"));

   bool found = selectTimerByAiring->find();
   selectTimerByAiring->freeResult();

   return found;
}

//***************************************************************************
// Match Criterias
//***************************************************************************

int cSearchTimer::matchCriterias(cDbRow* searchTimer, cDbRow* event)
{
   const char* channelids = searchTimer->getStrValue("CHANNELIDS");
   int chexclude = searchTimer->getIntValue("CHEXCLUDE");
   int rangeStart = searchTimer->getValue("STARTTIME")->isNull() ? (int)na : searchTimer->getIntValue("STARTTIME");
   int rangeEnd = searchTimer->getValue("ENDTIME")->isNull() ? (int)na : searchTimer->getIntValue("ENDTIME");
   int nextDays = searchTimer->getValue("NEXTDAYS")->isNull() ? (int)na : searchTimer->getIntValue("NEXTDAYS");
   int chNumMin = searchTimer->getIntValue("CHNUMMIN");
   int chNumMax = searchTimer->getIntValue("CHNUMMAX");
   int chNumber = na;

   const char* channelid = event->getStrValue("CHANNELID");
   time_t starttime = event->getIntValue("STARTTIME");
   int hhmm = l2hhmm(starttime);

   // check if channel known to VDRs

   mapDb->clear();
   mapDb->setValue("CHANNELID", channelid);

   if (!selectChannelFromMap->find() || mapDb->getIntValue("UNKNOWNATVDR") > 0)
   {
      mapDb->reset();
      tell(eloDetail, "AUTOTIMER: Skipping hit, channelid '%s' is unknown at least on one VDR!",
           event->getStrValue("CHANNELID"));
      return no;
   }

   chNumber = mapDb->getIntValue("ORDER");
   mapDb->reset();

   // check channel number

   if (chNumMax > 0 && chNumber > chNumMax)
   {
      tell(eloDetail, "AUTOTIMER: Skipping hit due to channel number - '%d' > '%d'", chNumber, chNumMax);
      return no;
   }

   if (chNumMin > 0 && chNumber < chNumMin)
   {
      tell(eloDetail, "AUTOTIMER: Skipping hit due to channel number - '%d' < '%d'", chNumber, chNumMin);
      return no;
   }

   // check channelid matches

   if (!isEmpty(channelids))
   {
      if (!chexclude && !strstr(channelids, channelid))
      {
         tell(eloDetail, "AUTOTIMER: Skipping hit due to channelid - '%s' not in '%s'",
              event->getStrValue("CHANNELID"), channelids);
         return no;
      }
      else if (chexclude && strstr(channelids, channelid))
      {
         tell(eloDetail, "AUTOTIMER: Skipping hit due to channelid - '%s' it in '%s'",
              event->getStrValue("CHANNELID"), channelids);
         return no;
      }
   }

   // check start

   if (rangeStart > 0 && hhmm < rangeStart)
   {
      tell(eloSearch, "AUTOTIMER: Skipping due to range (start before range)");
      return no;
   }

   if (rangeEnd > 0 && hhmm > rangeEnd)
   {
      tell(eloDetail, "AUTOTIMER: Skipping due to range (start behind range)");
      return no;
   }

   if (nextDays > 0 && event->getIntValue("STARTTIME") > time(0) + tmeSecondsPerDay * nextDays)
   {
      tell(eloDetail, "AUTOTIMER: Skipping event starting at '%s' due to nextdays of (%d) (start behind range)",
           l2pTime(event->getIntValue("STARTTIME")).c_str(), nextDays);
      return no;
   }

   // check range ... is start event in nextdays ...

   return yes;
}

//***************************************************************************
// Get Search Matches
//***************************************************************************

//  hideDone: only the matches the search timer would create a timer for (or already has one),
//            like updateSearchTimers() matches already done (timersdone) and their repetitions
//            in the result are skipped

int cSearchTimer::getSearchMatches(cDbRow* searchTimer, json_t* obj, int start, int max, int hideDone)
{
   cDbStatement* select = 0;
   long searchtimerid = searchTimer->getIntValue("ID");
   const char* searchtimername = searchTimer->getStrValue("NAME");
   int count = 0;
   int end = max != na ? start + max : INT_MAX;

   if (checkConnection() != success)
      return fail;

   searchtimerDb->clear();

   if (searchtimerid > 0)
   {
      searchtimerDb->setValue("ID", searchtimerid);

      if (!searchtimerDb->find())
      {
         tell(eloWarning, "Warning: Searchtimer %ld not found!", searchtimerid);
         return fail;
      }

      searchTimer = searchtimerDb->getRow();
   }
   else if (!isEmpty(searchtimername))
   {
      searchtimerDb->setValue("NAME", searchtimername);

      if (!selectSearchTimerByName->find())
      {
         tell(eloWarning, "Warning: Searchtimer '%s' not found!", searchtimername);
         return fail;
      }

      searchTimer = searchtimerDb->getRow();
   }

   if (!(select = prepareSearchStatement(searchTimer)))
      return fail;

   // first pass: collect start time and title of all matches on non SD channels,
   //   a SD match with the same start time and title (the SD variant of a HD channel) is hidden

   std::set<std::string> hdMatches;

   useeventsDb->clear();

   for (int res = select->find(); res; res = select->fetch())
   {
      useeventsDb->find();  // get all fields ..

      if (!matchCriterias(searchTimer, useeventsDb->getRow()))
         continue;

      if (!isEmpty(mapDb->getStrValue("FORMAT")) && strcasecmp(mapDb->getStrValue("FORMAT"), "SD") != 0)
         hdMatches.insert(matchKey());
   }

   select->freeResult();

   json_t* oEvents = json_array();
   int repeatFields = searchTimer->getIntValue("REPEATFIELDS");
   std::set<std::string> newMatches;

   useeventsDb->clear();

   for (int res = select->find(); res; res = select->fetch())
   {
      useeventsDb->find();  // get all fields ..

      if (!matchCriterias(searchTimer, useeventsDb->getRow()))
         continue;

      if (strcasecmp(mapDb->getStrValue("FORMAT"), "SD") == 0 && hdMatches.count(matchKey()))
         continue;

      if (hideDone && repeatFields > 0)
      {
         timerDb->clear();
         timerDb->setValue("EVENTID", useeventsDb->getIntValue("USEID"));
         timerDb->setValue("CHANNELID", useeventsDb->getStrValue("CHANNELID"));

         bool planned = selectTimerByEventId->find();
         selectTimerByEventId->freeResult();

         if (!planned)
         {
            if (isAlreadyDone(repeatFields, nullptr, yes))
               continue;

            // a timer created in this run would block the later repetitions of the event

            if (repeatFields & sfTitle || repeatFields & sfFolge)
            {
               std::string key = useeventsDb->getStrValue("COMPTITLE");

               if (repeatFields & sfFolge)
                  key += std::string("|") + useeventsDb->getStrValue("COMPSHORTTEXT");

               if (!newMatches.insert(key).second)
                  continue;
            }
         }
      }

      count++;

      if (count < start || count >= end)
         continue;

         // add to json object

      json_t* oData = json_object();

      addFieldToJson(oData, useeventsDb, "USEID", no, "id");
      addFieldToJson(oData, useeventsDb, "CHANNELID");
      addFieldToJson(oData, useeventsDb, "STARTTIME");
      addFieldToJson(oData, useeventsDb, "DURATION");
      addFieldToJson(oData, useeventsDb, "CATEGORY");
      addFieldToJson(oData, useeventsDb, "GENRE");
      addFieldToJson(oData, useeventsDb, "TITLE");
      addFieldToJson(oData, useeventsDb, "SHORTTEXT");
      addFieldToJson(oData, useeventsDb, "SHORTDESCRIPTION");
      addFieldToJson(oData, useeventsDb, "NUMRATING");
      addFieldToJson(oData, useeventsDb, "YEAR");
      addFieldToJson(oData, useeventsDb, "TIPP");
      addFieldToJson(oData, useeventsDb, "IMAGECOUNT");

      isAlreadyDone(repeatFields, oData, yes);

      // timer for this Event pending?

      timerDb->clear();
      timerDb->setValue("EVENTID", useeventsDb->getIntValue("USEID"));
      timerDb->setValue("CHANNELID", useeventsDb->getStrValue("CHANNELID"));

      if (selectTimerByEventId->find())
         addFieldToJson(oData, timerDb, "ID", no, "TIMERID");

      selectTimerByEventId->freeResult();

      json_array_append_new(oEvents, oData);
   }

   select->freeResult();
   delete select;

   searchtimerDb->reset();

   json_object_set_new(obj, "start", json_integer(start));
   json_object_set_new(obj, "count", json_integer(count));
   json_object_set_new(obj, "events", oEvents);

   return success;
}

//***************************************************************************
// Match Key (start time and title of the current event)
//***************************************************************************

std::string cSearchTimer::matchKey()
{
   return std::to_string(useeventsDb->getIntValue("STARTTIME")) + "|" + useeventsDb->getStrValue("COMPTITLE");
}

//***************************************************************************
// Get Done For Event by Searchtimer
//***************************************************************************

int cSearchTimer::getDoneFor(cDbRow* searchTimer, cDbRow* useevent, json_t* obj)
{
   if (checkConnection() != success)
      return fail;

   searchtimerDb->clear();
   searchtimerDb->setValue("ID", searchTimer->getIntValue("ID"));

   if (!searchtimerDb->find())
   {
      tell(eloWarning, "Warning: Searchtimer %ld not found", searchTimer->getIntValue("ID"));
      return fail;
   }

   useeventsDb->clear();
   useeventsDb->setBigintValue("CNTEVENTID", useevent->getBigintValue("CNTEVENTID"));
   useeventsDb->setValue("CHANNELID", useevent->getStrValue("CHANNELID"));
   useeventsDb->setValue("CNTSOURCE", useevent->getStrValue("CNTSOURCE"));

   if (!useeventsDb->find())
   {
      tell(eloWarning, "Warning: Event '%s/%" PRId64 "/%s' not found",
           useevent->getStrValue("CHANNELID"),
           useevent->getBigintValue("CNTEVENTID"),
           useevent->getStrValue("CNTSOURCE"));

      return fail;
   }

   isAlreadyDone(searchtimerDb->getIntValue("REPEATFIELDS"), obj, yes);

   useeventsDb->reset();
   searchtimerDb->reset();

   return success;
}

//***************************************************************************
// Update Search Timers
//***************************************************************************

int cSearchTimer::updateSearchTimers(int force, const char* reason)
{
   uint64_t start = cMyTimeMs::Now();
   long total = 0;

   tell(eloSearch, "AUTOTIMER: Updating searchtimers due to '%s' %s", reason, force ? "(force)" : "");

   if (checkConnection() != success)
      return fail;

   // timers, VDRs and tuners to choose the VDR of new timers, loaded here since it uses the same tables
   //   as the loop below

   restoreRefusedDones();       // a refused move must not lead to an additional timer for a repeat
   closeMissedDones();          // but a missed broadcast must not block the repeat
   distribution.reset();

   if (isDistributionOn())
   {
      distribution.reset(new cTccState);

      if (loadTccState(*distribution) != success)
         distribution.reset();
   }

   searchtimerDb->clear();

   for (int res = selectActiveSearchtimers->find(); res; res = selectActiveSearchtimers->fetch())
   {
      long hits = 0;
      cDbStatement* select = 0;

      // searchtimer updated after last run or force?

      if (!force && searchtimerDb->getIntValue("MODSP") <= searchtimerDb->getIntValue("LASTRUN"))
         continue;

      select = prepareSearchStatement(searchtimerDb->getRow());

      if (!select)
      {
         lastSearchTimerUpdate = time(0);                         // protect for infinite call on error
         distribution.reset();
         return 0;
      }

      useeventsDb->clear();

      for (int res = select->find(); res; res = select->fetch())
      {
         time_t starttime = useeventsDb->getIntValue("STARTTIME");
         int weekday = weekdayOf(starttime);

         tell(eloDetail, "AUTOTIMER: Found event (%s) '%s' / '%s'  (%ld/%s) at day %d",
              l2pTime(starttime).c_str(),
              useeventsDb->getStrValue("TITLE"),
              useeventsDb->getStrValue("SHORTTEXT"),
              useeventsDb->getIntValue("USEID"),
              useeventsDb->getStrValue("CHANNELID"),
              weekday);

         useeventsDb->find();  // get all fields ..

         // match

         if (!matchCriterias(searchtimerDb->getRow(), useeventsDb->getRow()))
         {
            useeventsDb->reset();
            continue;
         }

         // check if event already recorded or schedule for recording

         if (!isAlreadyDone(searchtimerDb->getIntValue("REPEATFIELDS")))
         {
            timerDb->clear();
            timerDb->setValue("EVENTID", useeventsDb->getIntValue("USEID"));

            if (selectRPTimerByEvent->find())
            {
               tell(eloDetail, "AUTOTIMER: Timer for event (%ld) '%s/%s' already scheduled, skipping",
                    useeventsDb->getIntValue("USEID"),
                    useeventsDb->getStrValue("TITLE"),
                    useeventsDb->getStrValue("SHORTTEXT"));
            }
            else if (hasTimerOfAiring())
            {
               tell(eloDetail, "AUTOTIMER: Timer (%ld) of event (%ld) records the broadcast of event (%ld) '%s/%s' already, skipping",
                    timerDb->getIntValue("ID"),
                    timerDb->getIntValue("EVENTID"),
                    useeventsDb->getIntValue("USEID"),
                    useeventsDb->getStrValue("TITLE"),
                    useeventsDb->getStrValue("SHORTTEXT"));
            }
            else
            {
// #TODO       time_t lEndTime = useeventsDb->getIntValue("DURATION");
// #TODO       int count = getUsedTransponderAt(useeventsDb->getIntValue("STARTTIME"), lEndTime);
// #TODO       if (count <= availableTransponders)
               {
                  if (createTimer(searchtimerDb->getIntValue("ID")) == success)
                     hits++;
               }
//             else
//                tell(eloSearch, "AUTOTIMER: Skipping due to");
            }

            selectRPTimerByEvent->freeResult();
            useeventsDb->reset();
         }
      }

      total += hits;

      select->freeResult();
      delete select;

      searchtimerDb->find();
      searchtimerDb->setValue("LASTRUN", time(0));

      if (hits)
         searchtimerDb->setValue("HITS", searchtimerDb->getIntValue("HITS") + hits);

      searchtimerDb->update();
   }

   selectActiveSearchtimers->freeResult();
   distribution.reset();
   lastSearchTimerUpdate = time(0);

   tell(eloSearch, "AUTOTIMER: Update done after %s, created (%ld) timers",
        ms2Dur(cMyTimeMs::Now()-start).c_str(), total);

   return total;
}

//***************************************************************************
// Is Already Done
//  - ignoreId: done entry of a planned timer which is checked again. Then only recordings and other timers
//    which are still planned count, not the ones deleted or switched off - else no timer would be left
//***************************************************************************

int cSearchTimer::isAlreadyDone(int repeatfields, json_t* obj, int silent, long ignoreId)
{
   if (repeatfields <= 0)
      return false;

   if (isAlreadyDone(repeatfields, obj, silent, ignoreId, false))
      return true;

   // not found by the texts of the done entries -> try the ones corrected by the EPG rules

   if ((obj && json_object_get(obj, "dones")) || !(repeatfields & (sfTitle | sfFolge)))
      return false;

   return isAlreadyDone(repeatfields, obj, silent, ignoreId, true);
}

int cSearchTimer::isAlreadyDone(int repeatfields, json_t* obj, int silent, long ignoreId, bool corrected)
{
   // corrected: compare with table timersdonerules (r), else only with timersdone (d)

   const std::string compTitle = corrected ? "r.comptitle" : "d.comptitle";
   const std::string compShortText = corrected ? "r.compshorttext" : "d.compshorttext";

   // --------------------------------------
   // check timersdone to avoid repeading

   // prepare statement ...

   selectDoneTimer->clear();
   selectDoneTimer->build("select ");
   selectDoneTimer->bind("ID", cDBS::bndOut);
   selectDoneTimer->bind("STATE", cDBS::bndOut, ", ");
   selectDoneTimer->build(" from %s d", timersDoneDb->TableName());

   if (corrected)
      selectDoneTimer->build(" inner join %s r on r.%s = d.%s", timersDoneRulesDb->TableName(),
                             timersDoneRulesDb->getField("DONEID")->getDbName(), timersDoneDb->getField("ID")->getDbName());

   selectDoneTimer->build(" where ");

   // retry only 'F'ailed and re'J'ected timers, don't retry 'D'eleted timers sice they are deleted by user

   selectDoneTimer->build(" d.%s not in ('F','J')",    // mysql ignoring case by default!
                          timersDoneDb->getField("STATE")->getDbName());

   if (ignoreId)
      selectDoneTimer->build(" and d.%s <> %ld and (d.%s = '%c' or (d.%s in ('%c','%c') and exists (select 1 from %s t where t.%s = d.%s and %s)))",
                             timersDoneDb->getField("ID")->getDbName(), ignoreId,
                             timersDoneDb->getField("STATE")->getDbName(), tdsRecordingDone,
                             timersDoneDb->getField("STATE")->getDbName(), tdsTimerCreated, tdsTimerRequested,
                             timerDb->TableName(), timerDb->getField("DONEID")->getDbName(),
                             timersDoneDb->getField("ID")->getDbName(), livingTimer("t").c_str());

   // plain column compares (instead of field(..., ifnull(col, ...))) to allow
   //   the use of the indices (index merge), 'nullAs' is the value a NULL column
   //   is compared as - the compare values are compressed (only A-Z, 0-9, umlauts),
   //   no quoting needed

   auto eq = [](const char* col, const char* nullAs, const char* value) -> std::string
   {
      if (strcasecmp(value, nullAs) == 0)                     // mysql ignoring case by default!
         return "(" + std::string(col) + " is null or " + col + " = '" + value + "')";

      return std::string(col) + " = '" + value + "'";
   };

   if (repeatfields & sfTitle || repeatfields & sfFolge)  // 'Folge' vergleichen und 'Titel' nicht macht keinen Sinn
   {
      const char* title = useeventsDb->getStrValue("COMPTITLE");
      const char* shortName = useeventsDb->getStrValue("EPISODECOMPSHORTNAME");

      // corrected: only the columns of timersdonerules, a condition with columns of both
      //   tables would read all its rows for each event. Not found: entries whose title
      //   matches by the name of the episode only and whose shorttext is changed by a rule

      if (corrected)
         selectDoneTimer->build(" and (%s or %s)",
                                eq(compTitle.c_str(), "", title).c_str(),
                                eq(compTitle.c_str(), "", shortName).c_str());
      else
         selectDoneTimer->build(" and (%s or %s or %s or %s)",
                                eq(compTitle.c_str(), "", title).c_str(),
                                eq("d.episodecompshortname", "", title).c_str(),
                                eq(compTitle.c_str(), "", shortName).c_str(),
                                eq("d.episodecompshortname", "NoShortnameAvailable", shortName).c_str());
   }

   if (repeatfields & sfFolge)
   {
      const char* shortText = useeventsDb->getStrValue("COMPSHORTTEXT");
      const char* partName = useeventsDb->getStrValue("EPISODECOMPPARTNAME");

      selectDoneTimer->build(" and (%s or %s or %s or %s)",
                             eq(compShortText.c_str(), "NoShortnameAvailable", shortText).c_str(),
                             eq("d.episodecomppartname", "NoShortnameAvailable", shortText).c_str(),
                             eq(compShortText.c_str(), "NoShortnameAvailable", partName).c_str(),
                             eq("d.episodecomppartname", "NoShortnameAvailable", partName).c_str());
   }

   if (selectDoneTimer->prepare() != success)
   {
      tell("Error: AUTOTIMER: Prepare of statement for 'done' check failed, skipping");
      return ignoreId == 0;      // don't create a timer (0), but don't remove an existing one either
   }

   timersDoneDb->clear();

   bool result {false};
   json_t* oDones = json_array();
   int cnt = 0;

   for (int f = selectDoneTimer->find(); f; f = selectDoneTimer->fetch())
   {
      json_t* oData = json_object();
      long id = timersDoneDb->getIntValue("ID");
      const char* state = timersDoneDb->getStrValue("STATE");

      if (!silent)
         tell(eloDetail, "AUTOTIMER: The timer/recording exists with timerdone "
              "id %ld and state '%s', checked by '%s', skipping ...",
              id, state, selectDoneTimer->asText());

      if (!obj)
      {
         selectDoneTimer->freeResult();
         result = true;
         break;
      }

      // add to json object

      json_object_set_new(oData, "id", json_integer(id));
      json_object_set_new(oData, "state", json_string(state));
      json_array_append_new(oDones, oData);
      cnt++;

      selectDoneTimer->freeResult();
   }

   if (obj && cnt)
      json_object_set_new(obj, "dones", oDones);

   tell(eloDetail, "Check if '%s/%s' already recorded by fields (%d) -> '%s'",
        useeventsDb->getStrValue("TITLE"),
        useeventsDb->getStrValue("SHORTTEXT"),
        repeatfields, result ? "yes" : "no");

   return result;
}

//***************************************************************************
// TCC Timer Of Event
//  - the margins are only known by the VDR
//***************************************************************************

static cTccTimer tccTimerOfEvent(cDbTable* eventDb, cDbRow* timerRow)
{
   cTccTimer timer;

   timer.id = na;
   timer.channelId = eventDb->getStrValue("CHANNELID");
   timer.startTime = eventDb->getIntValue("STARTTIME");
   timer.endTime = timer.startTime + eventDb->getIntValue("DURATION");
   timer.begin = l2hhmm(timer.startTime);
   timer.end = l2hhmm(timer.endTime);
   timer.wakeupHours = timerRow->isNull("WAKEUPHOURS") ? (int)na : (int)timerRow->getIntValue("WAKEUPHOURS");

   return timer;
}

//***************************************************************************
// Choose VDR Of Event
//  - for the new timer 'timerRow' of the event in useeventsDb. With a fixed VDR or if the
//    distribution is off it's the VDR of the search timer
//  - replaces it a timer which the user has moved to a VDR, it stays there (and belongs to the user)
//***************************************************************************

std::string cSearchTimer::chooseVdrOfEvent(cDbRow* timerRow)
{
   std::string vdrUuid = searchtimerDb->getStrValue("VDRUUID");

   if (vdrUuid != "any" || !distribution)
      return vdrUuid;

   const RejectedTimer* rejected = findReplacedTimer(timerRow->getStrValue("FILE"));

   if (rejected && rejected->source != "epgd" && distribution->vdrs.count(rejected->vdrUuid))
   {
      timerRow->setValue("SOURCE", rejected->source.c_str());
      return rejected->vdrUuid;
   }

   vdrUuid = chooseVdr(*distribution, tccTimerOfEvent(useeventsDb, timerRow));

   tell(eloSearch, "AUTOTIMER: Selected VDR '%s' for event (%ld)",
        vdrUuid == "any" ? "any" : distribution->vdrs[vdrUuid].name.c_str(), useeventsDb->getIntValue("USEID"));

   return vdrUuid;
}

//***************************************************************************
// Create Timer
//
//  - searchtimerDb and useeventsDb has to be positioned and loaded
//***************************************************************************

int cSearchTimer::createTimer(int id)
{
   int status;
   int timerid;
   int retry = no;
   int doneid = 0;

   if (checkConnection() != success)
      return fail;

   const char* channelname = "";
   int namingmode = searchtimerDb->getIntValue("NAMINGMODE");
   const char* tmplExpression = searchtimerDb->getStrValue("TEMPLATE");

   // ------------------------------------------
   // lookup channel name to store in timersdone
   // (just as a additional 'debug' info)

   mapDb->clear();
   mapDb->setValue("CHANNELID", useeventsDb->getStrValue("CHANNELID"));

   // and check if VPS is enabled for this channel (at least one of its sources in the channelmap)

   bool channelVps {false};
   std::string mapName;

   for (int f = selectChannelFromMap->find(); f; f = selectChannelFromMap->fetch())
   {
      if (mapName.empty() && !isEmpty(mapDb->getStrValue("CHANNELNAME")))
         mapName = mapDb->getStrValue("CHANNELNAME");

      if (mapDb->getIntValue("VPS"))
         channelVps = true;
   }

   selectChannelFromMap->freeResult();

   channelname = !mapName.empty() ? mapName.c_str() : useeventsDb->getStrValue("CHANNELID");

   // ------------------------------------------
   // Create timer in timerdistribution ...

   cDbRow timerRow("timers");

   timerRow.clear();

   timerRow.setValue("ID", na);      // 'na' is the signal for modifyCreateTimer to create new timer
   timerRow.setValue("ACTIVE", yes);
   timerRow.setValue("TYPE", searchtimerDb->getStrValue("TYPE"));
   timerRow.setValue("SOURCE", "epgd");
   timerRow.setValue("EVENTID", useeventsDb->getIntValue("USEID"));
//    timerRow.setValue("_STARTTIME", useeventsDb->getIntValue("STARTTIME"));
   timerRow.setValue("EVTSTARTTIME", useeventsDb->getIntValue("STARTTIME"));
   timerRow.setValue("CHANNELID", useeventsDb->getStrValue("CHANNELID"));
   timerRow.setValue("NAMINGMODE", namingmode);
   timerRow.setValue("TEMPLATE", tmplExpression);
   timerRow.setValue("CHILDLOCK", searchtimerDb->getIntValue("CHILDLOCK"));
   timerRow.setValue("VDRUUID", searchtimerDb->getStrValue("VDRUUID"));
   timerRow.setValue("VPS", searchtimerDb->getIntValue("VPS") || channelVps ? yes : no);

   // without a value at the search timer leave it NULL, then the VDR which takes the timer
   //   uses its own default priority / lifetime (setting 0 here would override them)

   if (!searchtimerDb->isNull("PRIORITY"))
      timerRow.setValue("PRIORITY", searchtimerDb->getIntValue("PRIORITY"));

   if (!searchtimerDb->isNull("LIFETIME"))
      timerRow.setValue("LIFETIME", searchtimerDb->getIntValue("LIFETIME"));

   // same for the wakeup hours, then the epgd parameter 'timerWakeupHours' is used

   if (!searchtimerDb->isNull("WAKEUPHOURS"))
      timerRow.setValue("WAKEUPHOURS", searchtimerDb->getIntValue("WAKEUPHOURS"));

   timerRow.setValue("DIRECTORY", searchtimerDb->getStrValue("DIRECTORY"));

   timerRow.setValue("AUTOTIMERID", searchtimerDb->getIntValue("ID"));
   timerRow.setValue("AUTOTIMERNAME", searchtimerDb->getStrValue("NAME"));
   timerRow.setValue("AUTOTIMERINSSP", searchtimerDb->getIntValue("INSSP"));
   timerRow.setValue("EXPRESSION", searchtimerDb->getStrValue("EXPRESSION"));

   if (namingmode != tnmDefault)
   {
      // execupe python - calc recording name

      if (ptyRecName->execute(useeventsDb, namingmode, tmplExpression) == success)
      {
         tell(eloSearch, "Info: The recording name calculated by 'recording.py' is '%s'",
              ptyRecName->getResult());

         if (!isEmpty(ptyRecName->getResult()))
            timerRow.setValue("FILE", ptyRecName->getResult());
      }
   }

   // choose the VDR if the search timer has no fixed one

   std::string vdrUuid = chooseVdrOfEvent(&timerRow);

   timerRow.setValue("VDRUUID", vdrUuid.c_str());

   // for 'event' based timers, check on failed attemps for this eventid

   if (!timerRow.getValue("EVENTID")->isEmpty())
   {
      timerDb->clear();
      timerDb->setValue("EVENTID", timerRow.getIntValue("EVENTID"));
      timerDb->setValue("CHANNELID", timerRow.getStrValue("CHANNELID"));
      timerDb->setValue("VDRUUID", timerRow.getStrValue("VDRUUID"));
      timerDb->setCharValue("STATE", tsError);

      // max three retrys ..

      if (selectFailedTimerByEvent->find())
      {
         if (timerDb->getIntValue("RETRYS") > maxRetrys)
         {
            tell("Error: AUTOTIMER: Aborting timer create for event %ld, already %ld attempts failed ",
                 timerDb->getIntValue("EVENTID"),
                 timerDb->getIntValue("RETRYS"));

            selectFailedTimerByEvent->freeResult();

            return fail;
         }

         retry = yes;
         doneid = timerDb->getIntValue("DONEID");

         timerRow.setValue("ID", timerDb->getIntValue("ID"));            // signal for modifyCreateTimer to modify the existing timer
         timerRow.setValue("RETRYS", timerDb->getIntValue("RETRYS")+1);
      }

      selectFailedTimerByEvent->freeResult();
   }

   status = modifyCreateTimer(&timerRow, timerid, /*resetState = */ retry);

   // on scuccess add to timersdone ..

   if (status == success)
   {
      timersDoneDb->clear();

      if (doneid)
      {
         timersDoneDb->setValue("ID", doneid);

         if (!timersDoneDb->find())
            doneid = 0;
      }

      timersDoneDb->getValue("INFO")->setNull();      // the error of the refused request is obsolete
      timersDoneDb->setCharValue("STATE", tdsTimerRequested);
      timersDoneDb->setValue("SOURCE", "epgd");
      timersDoneDb->setValue("CHANNELID", useeventsDb->getStrValue("CHANNELID"));
      timersDoneDb->setValue("STARTTIME", useeventsDb->getIntValue("STARTTIME"));
      timersDoneDb->setValue("DURATION", useeventsDb->getIntValue("DURATION"));
      timersDoneDb->setValue("EXPRESSION", searchtimerDb->getStrValue("EXPRESSION"));
      timersDoneDb->setValue("AUTOTIMERID", id);
      timersDoneDb->setValue("AUTOTIMERNAME", searchtimerDb->getStrValue("NAME"));
      timersDoneDb->setValue("TIMERID", timerid);
      setDoneTexts();

      if (!isEmpty(channelname))
         timersDoneDb->setValue("CHANNELNAME", channelname);

      if (doneid)
      {
         timersDoneDb->update();
      }
      else
      {
         timersDoneDb->insert();
         doneid = timersDoneDb->getLastInsertId();
      }

      parent->message(1, 'I', "EPGD: Timer action", "Created timer (%d) for event '%s - %s / %s on channel '%s' at '%s', doneid is (%d)",
           timerid,
           l2pTime(useeventsDb->getIntValue("STARTTIME")).c_str(),
           useeventsDb->getStrValue("TITLE"), useeventsDb->getStrValue("SHORTTEXT"),
           channelname, toWeekdayName(weekdayOf(useeventsDb->getIntValue("STARTTIME"))),
           doneid);

      timerDb->clear();
      timerDb->setValue("ID", timerid);
      timerDb->setValue("VDRUUID", vdrUuid.c_str());

      if (timerDb->find())
      {
         timerDb->setValue("DONEID", doneid);
         timerDb->update();
      }

      // take it into account for the next timers of this run

      if (distribution && vdrUuid != "any")
      {
         cTccTimer timer = tccTimerOfEvent(useeventsDb, &timerRow);

         timer.id = timerid;
         addTimer(*distribution, vdrUuid, timer);
      }

      checkReplacedTimer(timerid, timerRow.getStrValue("FILE"), channelname);
   }

   return status;
}

//***************************************************************************
// Find Replaced Timer
//  - the timer rejected by checkTimers() which is replaced by the one for the event in
//    useeventsDb (same search timer and broadcast), if any
//***************************************************************************

const cSearchTimer::RejectedTimer* cSearchTimer::findReplacedTimer(const char* file)
{
   const char* compTitle = useeventsDb->getStrValue("COMPTITLE");
   const char* compShortText = useeventsDb->getStrValue("COMPSHORTTEXT");

   for (const auto& rejected : rejectedTimers)
   {
      if (rejected.autotimerId != searchtimerDb->getIntValue("ID"))
         continue;

      if (!isEmpty(file) && isSameTimerName(rejected.file.c_str(), file))
         return &rejected;

      if (!rejected.compShortText.empty() && rejected.compTitle == compTitle && rejected.compShortText == compShortText)
         return &rejected;
   }

   return nullptr;
}

//***************************************************************************
// Check Replaced Timer
//  - is the new timer (created for the event in useeventsDb) the replacement
//    of a timer rejected by checkTimers() (same search timer and broadcast)?
//***************************************************************************

int cSearchTimer::checkReplacedTimer(int newTimerId, const char* file, const char* channelname)
{
   const RejectedTimer* rejected = findReplacedTimer(file);

   if (!rejected)
      return no;

   for (auto it = rejectedTimers.begin(); it != rejectedTimers.end(); ++it)
   {
      if (&(*it) != rejected)
         continue;

      parent->message(0, 'I', "EPGD: Timer action", "Broadcast '%s' moved by the EPG provider to %s on '%s', "
                      "timer (%ld) replaced by timer (%d) of search timer '%s' (%ld)",
                      it->file.c_str(), l2pTime(useeventsDb->getIntValue("STARTTIME")).c_str(), channelname,
                      it->timerId, newTimerId, it->autotimerName.c_str(), it->autotimerId);

      rejectedTimers.erase(it);

      return yes;
   }

   return no;
}

//***************************************************************************
// Report Rejected Timers
//  - called after the search timer run, the not replaced ones are lost
//***************************************************************************

int cSearchTimer::reportRejectedTimers()
{
   int count {0};

   for (const auto& r : rejectedTimers)
   {
      parent->message(0, 'W', "EPGD: Timer action", "Timer (%ld) '%s' removed, its event (%ld) is no longer in the EPG "
                      "and search timer '%s' (%ld) found no replacement (broadcast cancelled?)",
                      r.timerId, r.file.c_str(), r.eventId, r.autotimerName.c_str(), r.autotimerId);
      count++;
   }

   rejectedTimers.clear();

   return count;
}

//***************************************************************************
// Modify Timer (copy paste from cMenuDb of epg2vdr/httpd)
//
//    - timerRow contains the destination vdrUuid
//***************************************************************************

int cSearchTimer::modifyCreateTimer(cDbRow* timerRow, int& newid, int createRetry)
{
   int status = success;
   int timerid = timerRow->getIntValue("ID");
   int knownTimer = timerid != na;
   int move = no;

   newid = na;
   connection->startTransaction();

   timerDb->clear();

   // lookup known (existing) timer

   if (knownTimer)
   {
      timerDb->copyValues(timerRow, cDBS::ftPrimary);

      if (!timerDb->find())
      {
         connection->commit();

         tell("Error: Timer (%d) at vdr '%s' not found, aborting modify request!",
              timerid, timerDb->getStrValue("VDRUUID"));

         return fail;
      }

      // found and all values are loaded!

      // move to another vdr?

      if (!timerDb->hasValue("VDRUUID", timerRow->getStrValue("VDRUUID")))
         move = yes;
   }
   else
   {
      timerDb->setValue("VDRUUID", timerRow->getStrValue("VDRUUID"));
   }

   if (move)
   {
      // request 'D'elete of 'old' timer

      timerDb->setCharValue("ACTION", taDelete);
      timerDb->setValue("SOURCE", timerRow->getStrValue("SOURCE"));
      status = timerDb->update();

      // triggerVdrs("TIMERJOB", timerDb->getStrValue("VDRUUID"));

      // create new on other vdr

      timerDb->copyValues(timerRow, cDBS::ftData);          // takeover all data (can be modified by user)
      timerDb->getValue("TCCMAILCNT")->setNull();           // report conflicts of the new timer
      timerDb->setValue("ID", 0);
      timerDb->setCharValue("ACTION", taCreate);
      status += timerDb->insert();
      newid = timerDb->getLastInsertId();

      if (status == success)
         tell(eloSearch, "Created 'move' request for timer (%d) at vdr '%s'", timerid, timerDb->getStrValue("VDRUUID"));
   }
   else
   {
      // create 'C'reate oder 'M'odify request ...

      timerDb->copyValues(timerRow, cDBS::ftData);
      timerDb->getValue("TCCMAILCNT")->setNull();           // report conflicts of the modified timer

      // createRetry ... verry special case ...

      if (createRetry)
      {
         timerDb->getValue("STATE")->setNull();
         timerDb->setCharValue("ACTION", taCreate);
      }
      else
      {
         timerDb->setCharValue("ACTION", knownTimer ? taModify : taCreate);
      }

      if (knownTimer)
      {
         status = timerDb->update();
         newid = timerid;
      }
      else
      {
         status = timerDb->insert();
         newid = timerDb->getLastInsertId();
      }

      if (status == success)
      {
         tell(eloSearch, "Created '%s' request for timer (%d), event (%ld) at vdr '%s' by autotimer (%ld)",
              knownTimer ? "modify" : "create",
              newid, timerDb->getIntValue("EVENTID"), timerDb->getStrValue("VDRUUID"),
              timerDb->getIntValue("AUTOTIMERID"));
      }
   }

   connection->commit();

   // triggerVdrs("TIMERJOB", timerDb->getStrValue("VDRUUID"));

   return status;
}

//***************************************************************************
// TCC Fit
//  - evalFit() with the wakeup hours of the timer, not set -> 'defaultHours'
//  - tccWithWakeup() resolves them for evalMove()
//***************************************************************************

static cTccTimer tccWithWakeup(const cTccTimer& timer, long defaultHours)
{
   cTccTimer t {timer};

   if (t.wakeupHours == na)
      t.wakeupHours = defaultHours;

   return t;
}

static cTccFit tccFit(const cTccVdr& vdr, cTunerCheck& tuners, const cTccTimer& timer,
                      const std::vector<cTccTimer>& vdrTimers, long ignoreId, long defaultHours)
{
   return evalFit(vdr, tuners, tccWithWakeup(timer, defaultHours), vdrTimers, ignoreId);
}

//***************************************************************************
// Get Timer Conflicts
//  - see findConflicts()
//  - with 'options' / 'proposals' each timer of a conflict is checked on
//    every other target VDR (a running timer never fits, reason 'running',
//    a VDR without published devices never fits, reason 'devices'),
//    the proposal is the first option which fits and solves the conflict: timers of search timers with VDR 'any'
//    first, then running VDRs before off ones, then the VDR with the fewest
//    timers during the timer
//  - a conflict which is solved by pending moves ('moving') gets no proposal,
//    and no options for the timers which are being moved
//***************************************************************************

int cSearchTimer::getTimerConflicts(std::vector<cTccConflict>& conflicts,
                                    std::map<long,std::vector<cTccOption>>* options,
                                    std::map<long,int>* proposals)
{
   cTccState state;

   conflicts.clear();

   if (options)
      options->clear();

   if (proposals)
      proposals->clear();

   if (loadTccState(state) != success)
      return fail;

   time_t now = time(0);

   conflicts = findConflicts(state);
   markMoving(state, conflicts, now);

   std::map<std::string,std::vector<cTccTimer>>& vdrTimers = state.timers;
   std::map<std::string,cTccVdr>& vdrs = state.vdrs;
   std::map<std::string,cTunerCheck>& tuners = state.tuners;

   if (!options && !proposals)
      return success;

   // options and proposal of each conflict

   long defaultHours = state.wakeupHours;
   std::map<long,std::vector<cTccOption>> ownOptions;
   std::map<long,std::vector<cTccOption>>& allOptions = options ? *options : ownOptions;

   for (size_t i = 0; i < conflicts.size(); i++)
   {
      const cTccConflict& conflict = conflicts[i];
      std::vector<cTccOption>& conflictOptions = allOptions[i];
      std::vector<cTccCandidate> candidates;

      for (const auto& timer : conflict.timers)
      {
         if (std::any_of(conflict.moving.begin(), conflict.moving.end(), [&timer](const cTccMoving& m) { return m.timerId == timer.id; }))
            continue;

         bool solves = solvesConflict(tuners[conflict.vdrUuid], conflict, vdrTimers[conflict.vdrUuid], timer.id);

         for (const auto& vdr : vdrs)
         {
            if (vdr.first == conflict.vdrUuid || !vdr.second.target)
               continue;

            const std::vector<cTccTimer>& targetTimers = vdrTimers[vdr.first];
            cTccOption option;

            option.timerId = timer.id;
            option.fit = evalMove(vdr.second, tuners[vdr.first], tccWithWakeup(timer, defaultHours), targetTimers, now);
            option.solves = solves;
            conflictOptions.push_back(option);

            if (!option.fit.fits || !option.solves || !conflict.moving.empty())
               continue;

            cTccCandidate candidate;

            candidate.option = conflictOptions.size() - 1;
            candidate.fromAny = timer.fromAny;
            candidate.rank = vdrRank(state.order.c_str(), vdr.second.name.c_str());
            candidate.running = vdr.second.running;
            candidate.load = countOverlapping(timer, targetTimers);
            candidates.push_back(candidate);
         }
      }

      std::stable_sort(candidates.begin(), candidates.end(), proposalBefore);

      if (proposals)
         (*proposals)[i] = candidates.empty() ? -1 : candidates.front().option;

      tell(eloDetail, "TCC: Conflict at '%s' on '%s' has (%zu) options, %s",
           l2pTime(conflict.startTime).c_str(), conflict.vdrName.c_str(), conflictOptions.size(),
           !conflict.moving.empty() ? "already being solved by a move" : candidates.empty() ? "no proposal" : "with proposal");
   }

   return success;
}

//***************************************************************************
// Check Timer Fit
//  - does 'timer' fit on its own VDR and on each other target VDR with devices,
//    'ignoreId' is the timer itself if it already exists
//  - the own VDR comes first, also without devices (reason 'devices')
//***************************************************************************

int cSearchTimer::checkTimerFit(const cTccTimer& timer, long ignoreId, std::vector<cTccFit>& fits)
{
   cTccState state;

   fits.clear();

   if (loadTccState(state) != success)
      return fail;

   std::map<std::string,std::vector<cTccTimer>>& vdrTimers = state.timers;
   std::map<std::string,cTccVdr>& vdrs = state.vdrs;
   std::map<std::string,cTunerCheck>& tuners = state.tuners;
   long defaultHours = state.wakeupHours;
   auto own = vdrs.find(timer.vdrUuid);

   if (own != vdrs.end())
      fits.push_back(tccFit(own->second, tuners[own->first], timer, vdrTimers[own->first], ignoreId, defaultHours));

   for (const auto& vdr : vdrs)
   {
      if (vdr.first != timer.vdrUuid && vdr.second.target && tuners[vdr.first].hasDevices())
         fits.push_back(tccFit(vdr.second, tuners[vdr.first], timer, vdrTimers[vdr.first], ignoreId, defaultHours));
   }

   return success;
}

//***************************************************************************
// Check Timer Conflicts
//  - build the mail for the conflicts with at least one timer which wasn't
//    part of a former report
//***************************************************************************

int cSearchTimer::checkTimerConflicts(std::string& mailBody)
{
   int count = 0;
   cTccState state;

   tell(eloSearch, "TCC: Starting timer conflict check");
   mailBody = "";

   if (loadTccState(state) != success)
      return fail;

   time_t now = time(0);

   // check without the timers which are just moved, if the target VDR doesn't take the copy
   //   a later check reports the conflict

   removeMoving(state, now);

   for (const auto& conflict : findConflicts(state))
   {
      if (std::all_of(conflict.timers.begin(), conflict.timers.end(), [](const cTccTimer& t) { return t.reported; }))
         continue;

      count++;

      tell(eloSearch, "TCC: Conflict of %zu timers at '%s' on '%s'",
           conflict.timers.size(), l2pTime(conflict.startTime).c_str(), conflict.vdrName.c_str());

      mailBody +=
         "<tbody>"
         "<tr>"
         "<th style=\"text-align:left;vertical-align:top;white-space:nowrap;padding:15px 0 5px 0;border-bottom: 1px solid #ccc;\" colspan=\"6\">  conflict #"
         + num2Str(count) + " on VDR '" + conflict.vdrName
         + "' at " + l2pDate(conflict.startTime)
         + (conflict.kind == cTccConflict::ckLiveTuner ? " (no tuner free for live TV)" : "") + "</th>"
         "</tr>\n";

      mailBody += tccMailPart(conflict.timers);

      mailBody += "</tbody>";

      for (const auto& timer : conflict.timers)
         setTccReported(timer);

      // #TODO - reject autotimer ... ?
      // rejectTimer(timerDb->getRow());
   }

   tell(eloSearch, "TCC: Finished timer conflict check with (%d) conflicts", count);

   return count;
}

//***************************************************************************
// Load TCC State
//  - timers, VDRs and tuners needed for the conflict check and the distribution
//***************************************************************************

int cSearchTimer::loadTccState(cTccState& state)
{
   state = cTccState();

   if (checkConnection() != success)
      return fail;

   readTccTimers(state.timers);
   readTccVdrs(state.vdrs);
   loadAllTuners(state.vdrs, state.tuners);

   state.order = tccVdrOrder();
   state.wakeupHours = tccWakeupHours();

   for (const auto& vdr : state.timers)
   {
      const cTunerCheck& tuners = state.tuners[vdr.first];

      if (!tuners.hasDevices())
      {
         tell(eloSearch, "TCC: VDR '%s' didn't publish its devices, can't check its timers",
              vdr.second.front().vdrName.c_str());
         continue;
      }

      for (const auto& timer : vdr.second)
      {
         if (!tuners.isKnown(timer.channelId))
            tell(eloSearch, "TCC: Channel '%s' of timer (%ld) isn't received by '%s', ignoring",
                 timer.channelId.c_str(), timer.id, timer.vdrName.c_str());
      }
   }

   return success;
}

//***************************************************************************
// Read TCC Timers
//  - all active timers which aren't finished yet, by VDR
//***************************************************************************

void cSearchTimer::readTccTimers(std::map<std::string,std::vector<cTccTimer>>& timers)
{
   std::map<long,std::string> wantedVdrs;    // search timer id -> its VDR or 'any'
   const time_t vpsReserve = tccVpsReserve();

   timerDb->clear();
   vdrDb->clear();

   for (int f = selectAllTimer->find(); f; f = selectAllTimer->fetch())
   {
      cTccTimer timer;

      // calc 'start' and 'end' time of this timer ..

      if (!timerDb->getValue("DAY")->isNull())
      {
         int sDay = timerDb->getIntValue("DAY");
         int eDay = sDay;

         timer.begin = timerDb->getIntValue("STARTTIME");
         timer.end = timerDb->getIntValue("ENDTIME");

         if (timer.end < timer.begin)
            eDay += tmeSecondsPerDay;

         timer.startTime = sDay + timer.begin / 100 * tmeSecondsPerHour + timer.begin % 100 * tmeSecondsPerMinute;
         timer.endTime = eDay + timer.end / 100 * tmeSecondsPerHour + timer.end % 100 * tmeSecondsPerMinute;
      }
      else
      {
         // event based timer not yet assumed by its VDR -> DAY/STARTTIME/ENDTIME are set by the
         //   VDR first, until then take them from the event (the margins are only known by the VDR)

         useeventsDb->clear();
         useeventsDb->setValue("USEID", timerDb->getIntValue("EVENTID"));

         if (selectEvent->find())
         {
            timer.startTime = useeventsDb->getIntValue("STARTTIME");
            timer.endTime = timer.startTime + useeventsDb->getIntValue("DURATION");
            timer.begin = l2hhmm(timer.startTime);
            timer.end = l2hhmm(timer.endTime);
         }

         selectEvent->freeResult();
      }

      // the VDR stores a VPS timer without margins, but the recording follows the broadcast which may
      //   start earlier or end later -> keep the tuner reserved around the event. Not simply added to the
      //   times, a timer still waiting for the VPS time of its event has its margins

      if (timerDb->getIntValue("VPS"))
      {
         useeventsDb->clear();
         useeventsDb->setValue("USEID", timerDb->getIntValue("EVENTID"));

         if (selectEvent->find())
         {
            time_t start = useeventsDb->getIntValue("STARTTIME");

            timer.startTime = std::min(timer.startTime, start - vpsReserve);
            timer.endTime = std::max(timer.endTime, start + useeventsDb->getIntValue("DURATION") + vpsReserve);
         }

         selectEvent->freeResult();
      }

      if (timer.endTime <= time(0))
         continue;

      timer.id = timerDb->getIntValue("ID");
      timer.vdrUuid = timerDb->getStrValue("VDRUUID");
      timer.vdrName = vdrDb->getStrValue("NAME");
      timer.channelId = timerDb->getStrValue("CHANNELID");
      timer.file = timerDb->getStrValue("FILE");
      timer.reported = timerDb->getIntValue("TCCMAILCNT") > 0;
      timer.recording = timerDb->hasCharValue("STATE", tsRunning);
      timer.wakeupHours = timerDb->isNull("WAKEUPHOURS") ? (int)na : (int)timerDb->getIntValue("WAKEUPHOURS");

      timer.doneId = timerDb->getIntValue("DONEID");
      timer.byEpgd = timerDb->hasValue("SOURCE", "epgd");
      timer.assumed = timerDb->hasCharValue("ACTION", taAssumed) && timerDb->hasCharValue("STATE", tsPending);
      timer.inserted = timerDb->getIntValue("INSSP");

      // created by a search timer with VDR 'any' (looked up once per search timer)

      if (long autotimerId = timerDb->getIntValue("AUTOTIMERID"))
      {
         auto it = wantedVdrs.find(autotimerId);

         if (it == wantedVdrs.end())
         {
            searchtimerDb->clear();
            searchtimerDb->setValue("ID", autotimerId);

            std::string wanted = selectSearchTimerById->find() ? searchtimerDb->getStrValue("VDRUUID") : "";

            selectSearchTimerById->freeResult();
            it = wantedVdrs.insert({autotimerId, wanted}).first;
         }

         timer.wantedVdr = it->second;
         timer.fromAny = it->second == "any";
      }

      timers[timer.vdrUuid].push_back(timer);
   }

   selectAllTimer->freeResult();

   for (auto& vdr : timers)
      std::stable_sort(vdr.second.begin(), vdr.second.end(),
                       [](const cTccTimer& a, const cTccTimer& b) { return a.startTime < b.startTime; });
}

//***************************************************************************
// Read TCC VDRs
//  - all VDRs, 'attached' counts as running, anything else as off
//  - a target of a move is only a VDR shared in web, the row of epgd itself
//    (UUID 'epgd') never
//***************************************************************************

void cSearchTimer::readTccVdrs(std::map<std::string,cTccVdr>& vdrs)
{
   vdrDb->clear();

   for (int f = selectAllVdrs->find(); f; f = selectAllVdrs->fetch())
   {
      cTccVdr vdr;

      vdr.uuid = vdrDb->getStrValue("UUID");
      vdr.name = vdrDb->getStrValue("NAME");
      vdr.running = vdrDb->hasValue("STATE", "attached");
      vdr.hasMac = !isEmpty(vdrDb->getStrValue("MAC"));
      vdr.target = vdrDb->getIntValue("SHAREINWEB") > 0 && vdr.uuid != "epgd";

      vdrs[vdr.uuid] = vdr;
   }

   selectAllVdrs->freeResult();
}

//***************************************************************************
// Load All Tuners
//  - of each VDR, without devices (as the row of epgd itself) it can't be
//    checked and a move to it never fits (reason 'devices')
//***************************************************************************

void cSearchTimer::loadAllTuners(const std::map<std::string,cTccVdr>& vdrs, std::map<std::string,cTunerCheck>& tuners)
{
   for (const auto& vdr : vdrs)
      loadTuners(vdr.first.c_str(), tuners[vdr.first]);
}

//***************************************************************************
// TCC Wakeup Hours
//  - parameter 'timerWakeupHours', used for timers without own wakeup hours
//***************************************************************************

long cSearchTimer::tccWakeupHours()
{
   long int hours {0};

   parent->getParameter("epgd", "timerWakeupHours", hours);

   return hours;
}

//***************************************************************************
// TCC VPS Reserve
//  - parameter 'timerVpsReserve' (minutes), as seconds
//***************************************************************************

time_t cSearchTimer::tccVpsReserve()
{
   long int minutes {0};

   parent->getParameter("epgd", "timerVpsReserve", minutes);

   return minutes * tmeSecondsPerMinute;
}

//***************************************************************************
// TCC VDR Order
//  - parameter 'timerVdrOrder', the VDRs preferred as target of a move
//    (names separated by comma, empty -> no fixed order)
//***************************************************************************

std::string cSearchTimer::tccVdrOrder()
{
   // room for the whole column (500 characters with up to 4 bytes each), a truncated list would
   //   end with the name of an unknown VDR

   char order[2000+TB] {};

   parent->getParameter("epgd", "timerVdrOrder", order, sizeof(order));

   return order;
}

//***************************************************************************
// Load Tuners
//  - the devices and the channels they can receive, as published by the VDR
//  - and its setting to keep a tuner free for live TV (not set by older
//    epg2vdr versions -> off)
//***************************************************************************

void cSearchTimer::loadTuners(const char* vdrUuid, cTunerCheck& tuners)
{
   vdrDb->clear();
   vdrDb->setValue("UUID", vdrUuid);

   tuners.setKeepLiveTuner(vdrDb->find() && vdrDb->getIntValue("KEEPLIVETUNER") > 0);

   vdrDb->reset();

   vdrDevicesDb->clear();
   vdrDevicesDb->setValue("VDRUUID", vdrUuid);

   for (int f = selectVdrDevices->find(); f; f = selectVdrDevices->fetch())
      tuners.addDevice(vdrDevicesDb->getIntValue("DEVICE"), vdrDevicesDb->getIntValue("BONDGROUP"));

   selectVdrDevices->freeResult();

   vdrChannelsDb->clear();
   vdrChannelsDb->setValue("VDRUUID", vdrUuid);

   for (int f = selectVdrChannels->find(); f; f = selectVdrChannels->fetch())
      tuners.addReception(vdrChannelsDb->getStrValue("CHANNELID"), vdrChannelsDb->getIntValue("DEVICE"),
                          vdrChannelsDb->getStrValue("TRANSPONDER"), vdrChannelsDb->getStrValue("BONDKEY"));

   selectVdrChannels->freeResult();
}

//***************************************************************************
// Set TCC Reported
//***************************************************************************

void cSearchTimer::setTccReported(const cTccTimer& timer)
{
   // only this field, the row may be changed by the VDR or the web frontend meanwhile

   const char* field = timerDb->getField("TCCMAILCNT")->getDbName();

   connection->query("update %s set %s = ifnull(%s,0) + 1 where %s = %ld and %s = '%s'",
                     timerDb->TableName(), field, field,
                     timerDb->getField("ID")->getDbName(), timer.id,
                     timerDb->getField("VDRUUID")->getDbName(), timer.vdrUuid.c_str());
}

//***************************************************************************
// TCC Mail Part
//***************************************************************************

std::string cSearchTimer::tccMailPart(const std::vector<cTccTimer>& timers)
{
   std::string mailPart;

   for (const auto& timer : timers)
   {
      std::string transponder = timer.channelId.substr(0, timer.channelId.find_last_of("-"));
      std::string channelName {"unknown"};

      mapDb->clear();
      mapDb->setValue("CHANNELID", timer.channelId.c_str());

      if (selectChannelFromMap->find())
         channelName = mapDb->getStrValue("CHANNELNAME");

      selectChannelFromMap->freeResult();

      tell(eloDetail, "TCC: found (%ld) '%s'", timer.id, timer.file.c_str());

      // built as std::string - the timer file has no length limit, a fixed buffer
      //   overflowed with long file names and crashed epgd

      const std::string tdLeft = "<td style=\"text-align:left;vertical-align:top;white-space:nowrap;padding:3px 2px;\"><div>";
      const std::string tdRight = "<td style=\"text-align:right;vertical-align:top;white-space:nowrap;padding:3px 2px;\"><div>";
      const std::string tdEnd = "</div></td>\n";   // line breaks, see sendTccMail()

      mailPart += "<tr>"
         + tdLeft + transponder + tdEnd
         + tdLeft + channelName + tdEnd
         + tdLeft + std::to_string(timer.id) + tdEnd
         + tdLeft + timer.file + tdEnd
         + tdRight + hhmm2pTime(timer.begin) + tdEnd
         + tdRight + hhmm2pTime(timer.end) + tdEnd
         + "</tr>\n";
   }

   return mailPart;
}

// //***************************************************************************
// // Reject Timer
// //***************************************************************************

// int cSearchTimer::rejectTimer(cDbRow* timerRow)
// {
//    tell(eloSearch, "Rejecting timer (%ld)", timerRow->getIntValue("ID"));

//    timerJobsDb->clear();
//    timerJobsDb->setValue("TIMERID", timerRow->getIntValue("ID"));
//    timerJobsDb->setValue("DONEID", timerRow->getIntValue("DONEID"));
//    timerJobsDb->setValue("STATE", "J");
//    timerJobsDb->setValue("ASSUMED", "N");
//    timerJobsDb->insert();

//    tell(eloSearch, "Created delete job for timer (%ld)", timerRow->getIntValue("ID"));

//    return success;
// }

//***************************************************************************
// Is Distribution On
//***************************************************************************

bool cSearchTimer::isDistributionOn()
{
   long int on {no};

   parent->getParameter("epgd", "timerDistribution", on);

   return on;
}

//***************************************************************************
// VDR For New Timer
//  - for a timer without fixed VDR which isn't created by a search timer
//***************************************************************************

std::string cSearchTimer::vdrForNewTimer(const cTccTimer& timer)
{
   cTccState state;

   if (!isDistributionOn() || loadTccState(state) != success)
      return "any";

   return chooseVdr(state, timer);
}

//***************************************************************************
// Distribute Timers
//  - move timers of search timers with VDR 'any' to solve conflicts, and the ones of search timers
//    which got a fixed VDR meanwhile to this VDR
//  - a move needs two steps: create a copy at the target VDR and delete the old timer as soon as the
//    target has taken the copy. The state is only stored in the timers itself (same done entry)
//  - started moves are finished also if the distribution was switched off
//  - returns the number of changes, the VDRs have to be triggered then
//***************************************************************************

int cSearchTimer::distributeTimers()
{
   int count {0};
   cTccState state;
   time_t now = time(0);

   if (checkConnection() != success)
      return 0;

   count += withdrawCancelledCopies();

   if (loadTccState(state) != success)
      return count;

   readRefused(state);
   restoreRefusedDones();

   for (const auto& c : evalCopies(state, now))
   {
      if (c.action == cTccCopy::caDeleteOld)
      {
         tell(eloInfo, "Info: Timer (%ld) '%s' was taken by '%s', removing timer (%ld) of '%s'",
              c.copy.id, c.copy.file.c_str(), c.copy.vdrName.c_str(), c.old.id, c.old.vdrName.c_str());

         count += requestDelete(c.old);
      }
      else if (c.action == cTccCopy::caWithdraw)
      {
         // without effect if the copy has another open request, then again with the next run

         if (!(c.copy.assumed ? requestDelete(c.copy) : withdrawCopy(c.copy)))
            continue;

         parent->message(1, 'I', "EPGD: Timer action", "Timer '%s' at %s isn't moved from '%s' to '%s', %s",
                         c.old.file.c_str(), l2pTime(c.old.startTime).c_str(), c.old.vdrName.c_str(), c.copy.vdrName.c_str(),
                         !c.old.byEpgd ? "it was changed by the user" :
                         c.old.wantedVdr == c.old.vdrUuid ? "this is the VDR of its search timer now" : "it wasn't taken in time");
         count++;
      }
   }

   if (!isDistributionOn())
      return count;

   for (const auto& move : planMoves(state, now))
   {
      if (copyTimer(move) != success)
         continue;

      parent->message(1, 'I', "EPGD: Timer action", "Moving timer '%s' at %s from '%s' to '%s', %s",
                      move.timer.file.c_str(), l2pTime(move.timer.startTime).c_str(), move.timer.vdrName.c_str(),
                      state.vdrs[move.toUuid].name.c_str(), move.toFixed ? "the VDR of its search timer" : "due to a timer conflict");
      count++;
   }

   return count;
}

//***************************************************************************
// Copy Timer
//  - to another VDR, event based timers get their times by the VDR as when created
//***************************************************************************

int cSearchTimer::copyTimer(const cTccMove& move)
{
   timerDb->clear();
   timerDb->setValue("ID", move.timer.id);
   timerDb->setValue("VDRUUID", move.timer.vdrUuid.c_str());

   // changed meanwhile by the VDR or the user -> decide again with the next run

   if (!timerDb->find() || !timerDb->hasCharValue("ACTION", taAssumed) || !timerDb->hasCharValue("STATE", tsPending)
       || !timerDb->hasValue("SOURCE", "epgd"))
   {
      timerDb->reset();
      return fail;
   }

   for (const char* name : {"TCCMAILCNT", "WRNCOUNT", "RETRYS", "INFO", "AUX"})
      timerDb->getValue(name)->setNull();

   if (!timerDb->getValue("EVENTID")->isEmpty())
      for (const char* name : {"DAY", "STARTTIME", "ENDTIME"})
         timerDb->getValue(name)->setNull();

   timerDb->setValue("ID", 0);
   timerDb->setValue("VDRUUID", move.toUuid.c_str());
   timerDb->setCharValue("STATE", tsUnknown);
   timerDb->setCharValue("ACTION", taCreate);

   int status = timerDb->insert();

   timerDb->reset();

   return status;
}

//***************************************************************************
// Request Delete
//  - by the VDR of the timer, the done entry is kept since the other timer uses it
//***************************************************************************

int cSearchTimer::requestDelete(const cTccTimer& timer)
{
   // only the action and only if there is no other request meanwhile

   if (connection->query("update %s set %s = '%c', %s = '%s' where %s = %ld and %s = '%s' and %s = '%c' and %s = '%c'",
                         timerDb->TableName(),
                         timerDb->getField("ACTION")->getDbName(), taDelete,
                         timerDb->getField("INFO")->getDbName(), infoMoved,
                         timerDb->getField("ID")->getDbName(), timer.id,
                         timerDb->getField("VDRUUID")->getDbName(), connection->escapeSqlString(timer.vdrUuid.c_str()).c_str(),
                         timerDb->getField("ACTION")->getDbName(), taAssumed,
                         timerDb->getField("STATE")->getDbName(), tsPending) != success)
      return 0;

   return mysql_affected_rows(connection->getMySql()) > 0;
}

//***************************************************************************
// Withdraw Copy
//  - not taken by its VDR, therefore without a request to it
//***************************************************************************

int cSearchTimer::withdrawCopy(const cTccTimer& copy)
{
   if (connection->query("update %s set %s = '%c', %s = '%c', %s = '%s', %s = unix_timestamp() where %s = %ld and %s = '%s' and %s = '%c'",
                         timerDb->TableName(),
                         timerDb->getField("STATE")->getDbName(), tsDeleted,
                         timerDb->getField("ACTION")->getDbName(), taAssumed,
                         timerDb->getField("INFO")->getDbName(), infoMoved,
                         timerDb->getField("UPDSP")->getDbName(),
                         timerDb->getField("ID")->getDbName(), copy.id,
                         timerDb->getField("VDRUUID")->getDbName(), connection->escapeSqlString(copy.vdrUuid.c_str()).c_str(),
                         timerDb->getField("ACTION")->getDbName(), taCreate) != success)
      return 0;

   return mysql_affected_rows(connection->getMySql()) > 0;
}

//***************************************************************************
// Withdraw Cancelled Copies
//  - the timer was deleted or switched off while it was moved -> delete the copy too
//  - copies which weren't taken until the broadcast has started
//***************************************************************************

int cSearchTimer::withdrawCancelledCopies()
{
   struct Copy { cTccTimer timer; bool taken; };

   int count {0};
   std::vector<Copy> copies;

   timerDb->clear();

   for (int f = selectCancelledCopies->find(); f; f = selectCancelledCopies->fetch())
   {
      Copy c;

      c.timer.id = timerDb->getIntValue("ID");
      c.timer.vdrUuid = timerDb->getStrValue("VDRUUID");
      c.timer.doneId = timerDb->getIntValue("DONEID");
      c.taken = !timerDb->hasCharValue("ACTION", taCreate);
      copies.push_back(c);
   }

   selectCancelledCopies->freeResult();

   for (const auto& c : copies)
   {
      if (!(c.taken ? requestDelete(c.timer) : withdrawCopy(c.timer)))
         continue;

      count++;
      tell(eloInfo, "Info: Removing copy (%ld), its timer was deleted while it was moved or the copy wasn't taken in time", c.timer.id);

      // the VDR has kept the done entry since the copy used it -> set it here if it isn't used any more

      connection->query("update %s d set d.%s = '%c' where d.%s = %ld and d.%s in ('%c','%c')"
                        " and not exists (select 1 from %s t where t.%s = d.%s and t.%s <> %ld and t.%s in ('P','R','U','F') and t.%s not in ('D','T'))",
                        timersDoneDb->TableName(), timersDoneDb->getField("STATE")->getDbName(), tdsTimerDeleted,
                        timersDoneDb->getField("ID")->getDbName(), c.timer.doneId,
                        timersDoneDb->getField("STATE")->getDbName(), tdsTimerCreated, tdsTimerRequested,
                        timerDb->TableName(), timerDb->getField("DONEID")->getDbName(), timersDoneDb->getField("ID")->getDbName(),
                        timerDb->getField("ID")->getDbName(), c.timer.id,
                        timerDb->getField("STATE")->getDbName(), timerDb->getField("ACTION")->getDbName());
   }

   return count;
}

//***************************************************************************
// Read Refused
//  - the VDRs which couldn't create a copy (e.g. missing channel or event), don't try them again
//  - all VDRs if the user has deleted or switched off the moved timer
//***************************************************************************

void cSearchTimer::readRefused(cTccState& state)
{
   std::map<long,std::set<std::string>> refused;

   timerDb->clear();

   for (int f = selectRefusedCopies->find(); f; f = selectRefusedCopies->fetch())
      refused[timerDb->getIntValue("DONEID")].insert(timerDb->getStrValue("VDRUUID"));

   selectRefusedCopies->freeResult();

   // the user has deleted or switched off the moved timer and kept this one -> don't move it again

   timerDb->clear();

   for (int f = selectUserDeleted->find(); f; f = selectUserDeleted->fetch())
      for (const auto& vdr : state.vdrs)
         refused[timerDb->getIntValue("DONEID")].insert(vdr.first);

   selectUserDeleted->freeResult();

   if (refused.empty())
      return;

   for (auto& vdr : state.timers)
   {
      for (auto& timer : vdr.second)
      {
         auto it = refused.find(timer.doneId);

         if (it != refused.end())
            timer.refusedBy = it->second;
      }
   }
}

//***************************************************************************
// Restore Refused Dones
//  - a VDR which refuses the copy sets the done entry to 'create failed', but the old timer is still
//    planned. Without this the search timer would plan a repeat additionally
//***************************************************************************

int cSearchTimer::restoreRefusedDones()
{
   const char* state = timersDoneDb->getField("STATE")->getDbName();
   const char* doneid = timerDb->getField("DONEID")->getDbName();

   // binary, the column is case-insensitive and 'F' is a failed recording

   return connection->query("update %s set %s = '%c', %s = null where %s = binary '%c'"
                            " and %s in (select %s from %s where %s = '%c')"
                            " and %s in (select %s from %s where %s = '%c' and %s = '%c' and %s = 1)",
                            timersDoneDb->TableName(), state, tdsTimerCreated,
                            timersDoneDb->getField("INFO")->getDbName(), state, tdsTimerCreateFailed,
                            timersDoneDb->getField("ID")->getDbName(), doneid, timerDb->TableName(),
                            timerDb->getField("STATE")->getDbName(), tsError,
                            timersDoneDb->getField("ID")->getDbName(), doneid, timerDb->TableName(),
                            timerDb->getField("STATE")->getDbName(), tsPending,
                            timerDb->getField("ACTION")->getDbName(), taAssumed,
                            timerDb->getField("ACTIVE")->getDbName());
}

//***************************************************************************
// Close Missed Dones
//  - done entries still requested or planned although the broadcast is over and no timer is left which
//    could record it: no VDR has taken the timer or its VDR was off. They would block the episode forever
//  - a recording judged later by its VDR overwrites the state again
//***************************************************************************

int cSearchTimer::closeMissedDones()
{
   const char* state = timersDoneDb->getField("STATE")->getDbName();
   const char* info = timersDoneDb->getField("INFO")->getDbName();
   const char* id = timersDoneDb->getField("ID")->getDbName();
   const char* start = timersDoneDb->getField("STARTTIME")->getDbName();
   const char* duration = timersDoneDb->getField("DURATION")->getDbName();
   const char* tState = timerDb->getField("STATE")->getDbName();
   const char* tAction = timerDb->getField("ACTION")->getDbName();
   const char* tEvtStart = timerDb->getField("EVTSTARTTIME")->getDbName();
   const char* tDoneId = timerDb->getField("DONEID")->getDbName();

   // the timer still counts if it's planned or running, or if its request is open and the broadcast
   //   (which may have moved since the done entry was created) isn't over.
   // A timer closed by epgd ('cleanuped') may still be recording if its VDR is running, e.g. a VPS broadcast
   //   which takes longer. This VDR closes the done entry itself

   return connection->query("update %s d set d.%s = '%c', d.%s = '%s', d.%s = unix_timestamp()"
                            " where d.%s in ('%c','%c') and d.%s > 0 and d.%s + ifnull(d.%s, 0) < unix_timestamp() - %d"
                            " and not exists (select 1 from %s t where t.%s = d.%s"
                            " and (t.%s in ('%c','%c') or (ifnull(t.%s, '%c') not in ('%c','%c','%c','%c')"
                            " and t.%s + ifnull(d.%s, 0) >= unix_timestamp() - %d)"
                            " or (t.%s = '%c' and t.%s = 'cleanuped' and t.%s in (select v.uuid from vdrs v where v.state = 'attached'))))",
                            timersDoneDb->TableName(), state, tdsRecordingFailed, info, infoMissed,
                            timersDoneDb->getField("UPDSP")->getDbName(),
                            state, tdsTimerRequested, tdsTimerCreated, start, start, duration, missedMinTime,
                            timerDb->TableName(), tDoneId, id,
                            tState, tsPending, tsRunning, tAction, taAssumed, taAssumed, taFailed, taDelete, taReject,
                            tEvtStart, duration, missedMinTime,
                            tState, tsFinished, timerDb->getField("INFO")->getDbName(), timerDb->getField("VDRUUID")->getDbName());
}

//***************************************************************************
// Remove Copies
//  - the user deletes the timer 'timerid' together with its done entry, by which a copy is found
//***************************************************************************

int cSearchTimer::removeCopies(long doneid, long timerid)
{
   int count {0};
   cTccState state;

   readTccTimers(state.timers);

   for (const auto& vdr : state.timers)
   {
      for (const auto& timer : vdr.second)
      {
         if (timer.doneId == doneid && timer.id != timerid && timer.byEpgd && !timer.recording)
            count += timer.assumed ? requestDelete(timer) : withdrawCopy(timer);
      }
   }

   return count;
}
