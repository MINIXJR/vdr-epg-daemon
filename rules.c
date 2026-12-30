/*
 * rules.c: EPG rules of the user, applied to the events
 *
 * See the README file for copyright information and how to reach the author.
 *
 */

#include "epgd.h"
#include "lib/epgrulerow.h"

const int ruleDonesPerRun {2000};           // entries read at once, they contain long texts
const int minDescription {50};              // characters, shorter ones don't identify a programme
const int ruleDonesLookBack {100};          // already checked entries, checked again

//***************************************************************************
// Init / Exit
//***************************************************************************

int cEpgd::initRulesDb()
{
   int status {success};

   rulesDb = new cDbTable(connection, "epgrules");

   if (rulesDb->open() != success)
   {
      tell("Error: Can't open the table with the EPG rules, the events are stored without corrections");
      exitRulesDb();
      return success;
   }

   // select * from epgrules order by pos, id

   selectRules = new cDbStatement(rulesDb);

   selectRules->build("select ");
   selectRules->bindAllOut();
   selectRules->build(" from %s order by %s, %s", rulesDb->TableName(),
                      rulesDb->getField("POS")->getDbName(), rulesDb->getField("ID")->getDbName());

   status += selectRules->prepare();

   // select <data of the rules> from events
   //   where starttime + duration > unix_timestamp() and ifnull(delflg, 'N') != 'Y'

   static const char* ruleFields[] =
   {
      "TITLE", "SHORTTEXT", "LONGDESCRIPTION", "COMPTITLE", "COMPSHORTTEXT", "COMPLONGDESCRIPTION",
      "GENRE", "COUNTRY", "YEAR", "CONTENTS", "PARENTALRATING",
      "ORIGTITLE", "ORIGSHORTTEXT", "ORIGLONGDESCRIPTION", "RULEFLG",
      "EPISODECOMPNAME", "EPISODECOMPSHORTNAME", "EPISODECOMPPARTNAME", "EPISODELANG",
      nullptr
   };

   selectRuleEvents = new cDbStatement(eventsDb);

   selectRuleEvents->build("select ");
   selectRuleEvents->bind("EVENTID", cDBS::bndOut);
   selectRuleEvents->bind("CHANNELID", cDBS::bndOut, ", ");
   selectRuleEvents->bind("MASTERID", cDBS::bndOut, ", ");
   selectRuleEvents->bind("SOURCE", cDBS::bndOut, ", ");
   selectRuleEvents->bind("UPDSP", cDBS::bndOut, ", ");

   for (int i = 0; ruleFields[i]; i++)
      selectRuleEvents->bind(ruleFields[i], cDBS::bndOut, ", ");

   selectRuleEvents->build(" from %s where %s + %s > unix_timestamp() and ifnull(%s, 'N') != 'Y'",
                           eventsDb->TableName(),
                           eventsDb->getField("STARTTIME")->getDbName(),
                           eventsDb->getField("DURATION")->getDbName(),
                           eventsDb->getField("DELFLG")->getDbName());

   status += selectRuleEvents->prepare();

   // update events set <data of the rules>, updsp = ? where eventid = ? and channelid = ? and updsp <=> <the read one>
   //   the DVB events are stored by the VDR, don't overwrite one which was changed meanwhile

   readUpdSp.setField(eventsDb->getField("UPDSP"));
   updateRuleEvent = new cDbStatement(eventsDb);

   updateRuleEvent->build("update %s set ", eventsDb->TableName());
   updateRuleEvent->bind("UPDSP", cDBS::bndIn | cDBS::bndSet);

   for (int i = 0; ruleFields[i]; i++)
      updateRuleEvent->bind(ruleFields[i], cDBS::bndIn | cDBS::bndSet, ", ");

   updateRuleEvent->build(" where ");
   updateRuleEvent->bind("EVENTID", cDBS::bndIn | cDBS::bndSet);
   updateRuleEvent->bind("CHANNELID", cDBS::bndIn | cDBS::bndSet, " and ");
   updateRuleEvent->bindCmp(0, "UPDSP", &readUpdSp, "<=>", " and ");

   status += updateRuleEvent->prepare();

   // update timersdone d inner join timers t .. inner join events e ..
   //   set d.comptitle = ?, d.compshorttext = ?, d.complongdescription = ?, d.updsp = unix_timestamp()
   //   where d.state in ('Q','C','D') and d.comptitle = e.comptitle and e.eventid = ? and e.channelid = ?

   updateDoneOfEvent = new cDbStatement(eventsDb);

   updateDoneOfEvent->build("update timersdone d"
                            " inner join timers t on t.doneid = d.id"
                            " inner join %s e on e.masterid = t.eventid and e.channelid = t.channelid"
                            " set ", eventsDb->TableName());
   updateDoneOfEvent->bindCmp("d", "COMPTITLE", 0, "=");
   updateDoneOfEvent->bindCmp("d", "COMPSHORTTEXT", 0, "=", ", ");
   updateDoneOfEvent->bindCmp("d", "COMPLONGDESCRIPTION", 0, "=", ", ");
   updateDoneOfEvent->build(", d.updsp = unix_timestamp() where d.state in ('Q','C','D') and d.comptitle = e.comptitle");
   updateDoneOfEvent->bindCmp("e", "EVENTID", 0, "=", " and ");
   updateDoneOfEvent->bindCmp("e", "CHANNELID", 0, "=", " and ");

   status += updateDoneOfEvent->prepare();

   // select id, channelid, title, shorttext, longdescription, comptitle, compshorttext from timersdone
   //   where id > ? order by id limit 2000

   donesDb = new cDbTable(connection, "timersdone");
   if (donesDb->open(yes) != success) return fail;

   doneRulesDb = new cDbTable(connection, "timersdonerules");
   if (doneRulesDb->open(yes) != success) return fail;

   firstDoneId.setField(donesDb->getField("ID"));
   selectRuleDones = new cDbStatement(donesDb);

   selectRuleDones->build("select ");
   selectRuleDones->bind("ID", cDBS::bndOut);
   selectRuleDones->bind("CHANNELID", cDBS::bndOut, ", ");
   selectRuleDones->bind("TITLE", cDBS::bndOut, ", ");
   selectRuleDones->bind("SHORTTEXT", cDBS::bndOut, ", ");
   selectRuleDones->bind("LONGDESCRIPTION", cDBS::bndOut, ", ");
   selectRuleDones->bind("COMPTITLE", cDBS::bndOut, ", ");
   selectRuleDones->bind("COMPSHORTTEXT", cDBS::bndOut, ", ");
   selectRuleDones->build(" from %s where ", donesDb->TableName());
   selectRuleDones->bindCmp(0, "ID", &firstDoneId, ">");
   selectRuleDones->build(" order by %s limit %d", donesDb->getField("ID")->getDbName(), ruleDonesPerRun);

   status += selectRuleDones->prepare();
   lastRuleDoneId = na;

   if (status == success)
      loadEpgRules();

   return status;
}

int cEpgd::exitRulesDb()
{
   delete selectRules;        selectRules = nullptr;
   delete selectRuleEvents;   selectRuleEvents = nullptr;
   delete updateRuleEvent;    updateRuleEvent = nullptr;
   delete updateDoneOfEvent;  updateDoneOfEvent = nullptr;
   delete selectRuleDones;    selectRuleDones = nullptr;
   delete doneRulesDb;        doneRulesDb = nullptr;
   delete donesDb;            donesDb = nullptr;
   delete rulesDb;            rulesDb = nullptr;

   return done;
}

//***************************************************************************
// Load EPG Rules
//***************************************************************************

int cEpgd::loadEpgRules()
{
   std::vector<cEpgRule> rules;
   std::vector<std::string> errors;
   long int version {0};
   size_t active {0};

   if (!rulesDb)
      return fail;

   // read the version first, rules stored in the meantime are loaded again with the next check

   getParameter("epgd", "epgRulesVersion", version);

   rulesDb->clear();

   if (selectRules->execute() != success)        // an error isn't an empty list
      return fail;

   for (int f = selectRules->getAffected() > 0; f; f = selectRules->fetch())
   {
      const cEpgRule r = ruleOfRow(rulesDb->getRow());

      active += r.active;
      rules.push_back(r);
   }

   selectRules->freeResult();

   epgRules.set(rules, errors);
   epgRulesVersion = version;

   for (const auto& e : errors)
      tell(eloWarning, "Warning: Ignoring EPG rule %s", e.c_str());

   tell(eloInfo, "Loaded %zu EPG rules, %zu active", rules.size(), active);

   return success;
}

//***************************************************************************
// Apply EPG Rules
//***************************************************************************

int cEpgd::applyEpgRules(cDbRow* event)
{
   const int mask = applyRules(epgRules, event);

   for (const auto& w : epgRules.takeWarnings())
      tell(eloWarning, "Warning: EPG rule %s, first at '%s' (%s)", w.c_str(),
           event->getStrValue(mask & rfTitle ? "ORIGTITLE" : "TITLE"), event->getStrValue("CHANNELID"));

   return mask;
}

//***************************************************************************
// Check EPG Rules
//  - apply the rules to the loaded events if they were changed since the last run, merge them and
//    update the search timers
//  - updateFollows: the caller updates the episodes, useevents and the search timers
//  - returns 0 if there was nothing to do, fail (< 0) on errors, rulesRetryAt is the time of the retry then
//***************************************************************************

int cEpgd::checkEpgRules(bool updateFollows)
{
   long int version {0};
   long int applied {0};
   long int donesSince {0};
   bool merged {false};

   if (!rulesDb || !dbConnected())
      return 0;

   getParameter("epgd", "epgRulesVersion", version);
   getParameter("epgd", "epgRulesApplied", applied);
   getParameter("epgd", "epgRulesDonesSince", donesSince);      // set until the changed events are merged

   if (version == applied && (!donesSince || updateFollows))
   {
      if (!donesSince)
         rulesRetryAt = rulesFailedAt = 0;

      return 0;
   }

   // the VDRs must not store events meanwhile

   const cEpgdState::State stateBefore = actualState;
   const bool pause = stateBefore == cEpgdState::esStandby || stateBefore == cEpgdState::esBusyImages;

   if (pause)
      setState(cEpgdState::esBusyMatch, 0, no);

   int changed = applyChangedRules(version, applied, updateFollows, merged);

   if (changed < 0)
   {
      rulesRetryAt = time(0) + tmeSecondsPerMinute;

      if (!rulesFailedAt)
         rulesFailedAt = time(0);
   }
   else
   {
      rulesRetryAt = rulesFailedAt = 0;

      if (merged)
      {
         updateSearchTimers(yes, "epg rules changed");
         changed = std::max(changed, 1);               // the rest of an aborted run may be the merge only
      }
   }

   if (pause)
      setState(stateBefore, 0, no);

   return changed;
}

//***************************************************************************
// Apply Changed Rules
//  - returns the number of changed events, fail (< 0) on errors. A repeated call continues then
//***************************************************************************

int cEpgd::applyChangedRules(long version, long applied, bool updateFollows, bool& merged)
{
   int changed {0};
   long int donesSince {0};

   getParameter("epgd", "epgRulesDonesSince", donesSince);      // set -> an earlier run wasn't completed

   if (version != applied)
   {
      if (loadEpgRules() != success)
         return fail;

      uint64_t start = cMyTimeMs::Now();

      // the texts to compare with the already recorded ones, before the first event is changed:
      //  a failure repeats all steps with the next check

      if (updateRuleDones(yes) != success)
         return fail;

      changed = reapplyEpgRules();

      if (changed < 0)
         return fail;

      setParameter("epgd", "epgRulesApplied", epgRulesVersion);

      tell(eloInfo, "Applied the changed EPG rules to the loaded events, %d changed (%s)", changed,
           ms2Dur(cMyTimeMs::Now()-start).c_str());
   }

   if (updateFollows)
      return changed;

   if (!changed && !donesSince)
      return updateDonesOfRules() == success ? 0 : fail;        // the VDR may have stored events with the new rules already

   evaluateEpisodes();

   connection->startTransaction();
   cSystemNotification::startNotifyThread(5*tmeSecondsPerMinute);
   const int status = procMergeEpg->call(eloInfo);
   cSystemNotification::stopNotifyThread();

   if (status != success)
   {
      connection->rollback();
      tell("Error: The merge after applying the EPG rules failed, it will be repeated");
      return fail;
   }

   hideReplacedEvents();
   connection->commit();

   lastMergeAt = time(0);
   setParameter("epgd", "lastMergeAt", lastMergeAt);

   if (updateDonesOfRules() != success)
      return fail;

   merged = true;

   return changed;
}

//***************************************************************************
// Reapply EPG Rules
//  - returns the number of changed events, fail (< 0) on database errors
//***************************************************************************

int cEpgd::reapplyEpgRules()
{
   const int commitAfter {500};
   int status {success};
   int changed {0};
   int pending {0};
   long int donesSince {0};

   static const char* fields[] =
   {
      "TITLE", "SHORTTEXT", "LONGDESCRIPTION", "GENRE", "COUNTRY", "YEAR", "CONTENTS", "PARENTALRATING",
      "ORIGTITLE", "ORIGSHORTTEXT", "ORIGLONGDESCRIPTION", "RULEFLG"
   };

   auto data = [this](std::vector<std::string>& v)
   {
      v.clear();

      for (const auto& f : fields)
      {
         if (eventsDb->getValue(f)->getField()->getFormat() == cDBS::ffAscii || eventsDb->getValue(f)->getField()->getFormat() == cDBS::ffMText)
            v.push_back(eventsDb->getStrValue(f));
         else
            v.push_back(eventsDb->isNull(f) ? "" : std::to_string(eventsDb->getIntValue(f)));
      }
   };

   auto commit = [&]() -> int
   {
      pending = 0;
      return connection->commit();
   };

   std::vector<std::string> before, after;

   getParameter("epgd", "epgRulesDonesSince", donesSince);

   connection->startTransaction();

   // updateDonesOfRules() needs it also if this run is aborted. The VDR uses the new rules as soon as they
   //   are stored, the version is the time of this

   if (!donesSince && setParameter("epgd", "epgRulesDonesSince", std::min(epgRulesVersion, (long)time(0))) != success)
   {
      connection->rollback();
      return fail;
   }

   eventsDb->clear();

   if (selectRuleEvents->execute() != success)
   {
      connection->rollback();
      return fail;
   }

   for (int f = selectRuleEvents->getAffected() > 0; f; f = selectRuleEvents->fetch())
   {
      cDbRow* row = eventsDb->getRow();

      cSystemNotification::check();

      data(before);
      restoreOriginals(row);
      applyEpgRules(row);
      data(after);

      if (before == after)
         continue;

      bool compChanged {false};

      if (before[0] != after[0] || before[1] != after[1] || before[2] != after[2])
      {
         std::string title = eventsDb->getStrValue("COMPTITLE");
         std::string shortText = eventsDb->getStrValue("COMPSHORTTEXT");

         setCompFields(row);

         // lookup the episode again

         if (title != eventsDb->getStrValue("COMPTITLE") || shortText != eventsDb->getStrValue("COMPSHORTTEXT"))
         {
            eventsDb->getValue("EPISODECOMPNAME")->setNull();
            eventsDb->getValue("EPISODECOMPSHORTNAME")->setNull();
            eventsDb->getValue("EPISODECOMPPARTNAME")->setNull();
            eventsDb->getValue("EPISODELANG")->setNull();
            compChanged = true;
         }
      }

      if (eventsDb->isNull("UPDSP"))
         readUpdSp.setNull();
      else
         readUpdSp.setValue(eventsDb->getIntValue("UPDSP"));

      eventsDb->setValue("UPDSP", time(0));

      // the done entries of its timers, as long as the stored event has the old text to recognize them

      if (compChanged && (status = updateDoneOfEvent->execute()) != success)
         break;

      if ((status = updateRuleEvent->execute()) != success)
         break;

      if (!updateRuleEvent->getAffected())      // just stored by the VDR, it uses the new rules already
         continue;

      changed++;

      if (++pending >= commitAfter)
      {
         if ((status = commit()) != success)
            break;

         connection->startTransaction();
      }
   }

   selectRuleEvents->freeResult();

   if (status == success)
      status = commit();

   if (status != success)
   {
      connection->rollback();
      tell("Error: Applying the EPG rules to the loaded events failed after %d events", changed);
      return fail;
   }

   return changed;
}

//***************************************************************************
// Update Dones Of Rules
//  - The done entries of planned timers (and of the ones deleted by the user) have to match the events changed by checkEpgRules(),
//    else the search timers don't recognize the repeats.
//  - An event of the VDR may contain an other programme than at the creation of the timer, take the
//    texts only if it's the same one (title or description)
//  - after the merge, it may contain own procedures which change the events again. Not done
//    yet due to a restart -> done after the next merge
//***************************************************************************

int cEpgd::updateDonesOfRules()
{
   long int since {0};

   getParameter("epgd", "epgRulesDonesSince", since);

   if (!since)
      return done;

   connection->startTransaction();

   if (connection->query("update timersdone d"
                         " inner join timers t on t.doneid = d.id"
                         " inner join events e on e.masterid = t.eventid and e.channelid = t.channelid"
                         " set d.comptitle = e.comptitle, d.compshorttext = e.compshorttext,"
                         "  d.complongdescription = e.complongdescription, d.updsp = unix_timestamp()"
                         " where d.state in ('Q','C','D') and e.updsp >= %ld"
                         "  and (d.comptitle = e.comptitle or d.title in (e.title, e.origtitle)"
                         "   or (char_length(d.longdescription) >= %d and d.longdescription in (e.longdescription, e.origlongdescription)))",
                         since, minDescription) != success)
   {
      connection->rollback();
      return fail;
   }

   if (setParameter("epgd", "epgRulesDonesSince", 0L) != success)
   {
      connection->rollback();
      return fail;
   }

   return connection->commit();
}

//***************************************************************************
// Update Rule Dones
//  - Recorded episodes have the title of their event at this time. Store the corrected texts of these entries beside the
//    timersdone, isAlreadyDone() of the search timer looks for both.
//  - all: rules changed, else only the new entries
//***************************************************************************

int cEpgd::updateRuleDones(bool all)
{
   int status {success};
   int count {0};
   int changed {0};
   bool more {true};

   if (!selectRuleDones || !dbConnected())
      return done;

   all = all || lastRuleDoneId == na;

   // look some entries back, an other process may have committed a lower id meanwhile

   long lastId = all ? 0 : std::max(0L, lastRuleDoneId - ruleDonesLookBack);
   uint64_t start = cMyTimeMs::Now();

   connection->startTransaction();

   if (all)
      status = doneRulesDb->deleteWhere("1 = 1");

   while (status == success && more && !epgRules.empty())
   {
      donesDb->clear();
      firstDoneId.setValue(lastId);

      if ((status = selectRuleDones->execute()) != success)
         break;

      more = selectRuleDones->getAffected() == ruleDonesPerRun;

      for (int f = selectRuleDones->getAffected() > 0; f && status == success; f = selectRuleDones->fetch())
      {
         cEpgRuleEvent e;                   // without source, it isn't known anymore

         lastId = donesDb->getIntValue("ID");
         count++;

         e.channelId = donesDb->getStrValue("CHANNELID");
         e.title = donesDb->getStrValue("TITLE");
         e.shortText = donesDb->getStrValue("SHORTTEXT");
         e.description = donesDb->getStrValue("LONGDESCRIPTION");

         if (!(epgRules.apply(e) & (rfTitle | rfShortText)))
            continue;

         prepareCompressed(e.title);
         prepareCompressed(e.shortText);

         if (donesDb->hasValue("COMPTITLE", e.title.c_str()) && donesDb->hasValue("COMPSHORTTEXT", e.shortText.c_str()))
            continue;

         doneRulesDb->clear();
         doneRulesDb->setValue("DONEID", lastId);

         if (!all && doneRulesDb->find())   // known, one of the last entries
         {
            doneRulesDb->reset();
            continue;
         }

         doneRulesDb->clear();
         doneRulesDb->setValue("DONEID", lastId);
         setText(doneRulesDb->getRow(), "COMPTITLE", e.title);
         setText(doneRulesDb->getRow(), "COMPSHORTTEXT", e.shortText);

         status = doneRulesDb->insert();
         changed++;
      }

      selectRuleDones->freeResult();
      cSystemNotification::check();
   }

   if (status != success || connection->commit() != success)
   {
      connection->rollback();
      lastRuleDoneId = na;
      tell("Error: Applying the EPG rules to the done entries failed");
      return fail;
   }

   for (const auto& w : epgRules.takeWarnings())
      tell(eloWarning, "Warning: EPG rule %s, at the already recorded ones", w.c_str());

   lastRuleDoneId = std::max(lastId, all ? 0 : lastRuleDoneId);

   if (count && (all || changed))
      tell(eloInfo, "Applied the EPG rules to %d done entries, %d have other texts (%s)", count, changed,
           ms2Dur(cMyTimeMs::Now()-start).c_str());

   return success;
}
