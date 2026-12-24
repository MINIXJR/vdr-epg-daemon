/*
 * webrules.c: EPG rules of the web interface, see lib/epgrules.h
 *
 * See the README file for copyright information and how to reach the author.
 *
 */

#include <algorithm>

#include "lib/json.h"

#include "httpd.h"
#include "lib/epgrulerow.h"

//***************************************************************************
// Init / Exit
//***************************************************************************

int cEpgHttpd::initRulesDb()
{
   int status {success};

   rulesDb = new cDbTable(connection, "epgrules");
   if (rulesDb->open() != success) return fail;

   ruleEventsDb = new cDbTable(connection, "events");
   if (ruleEventsDb->open() != success) return fail;

   // select * from epgrules order by pos, id

   selectRules = new cDbStatement(rulesDb);

   selectRules->build("select ");
   selectRules->bindAllOut();
   selectRules->build(" from %s order by %s, %s", rulesDb->TableName(),
                      rulesDb->getField("POS")->getDbName(), rulesDb->getField("ID")->getDbName());

   status += selectRules->prepare();

   // select <data of the rules> from events, the same events which are corrected by the epgd
   //   where source != ? and starttime + duration > unix_timestamp() and ifnull(delflg, 'N') != 'Y'

   static const char* fields[] =
   {
      "CHANNELID", "MASTERID", "SOURCE", "STARTTIME", "TITLE", "SHORTTEXT", "LONGDESCRIPTION",
      "GENRE", "COUNTRY", "YEAR", "CONTENTS", "PARENTALRATING",
      "ORIGTITLE", "ORIGSHORTTEXT", "ORIGLONGDESCRIPTION", "RULEFLG", nullptr
   };

   ruleSkipSource.setField(ruleEventsDb->getField("SOURCE"));
   selectRuleEvents = new cDbStatement(ruleEventsDb);

   selectRuleEvents->build("select ");
   selectRuleEvents->bind("EVENTID", cDBS::bndOut);

   for (int i = 0; fields[i]; i++)
      selectRuleEvents->bind(fields[i], cDBS::bndOut, ", ");

   selectRuleEvents->build(" from %s where ", ruleEventsDb->TableName());
   selectRuleEvents->bindCmp(0, "SOURCE", &ruleSkipSource, "!=");
   selectRuleEvents->build(" and %s + %s > unix_timestamp() and ifnull(%s, 'N') != 'Y' order by %s, %s",
                           ruleEventsDb->getField("STARTTIME")->getDbName(),
                           ruleEventsDb->getField("DURATION")->getDbName(),
                           ruleEventsDb->getField("DELFLG")->getDbName(),
                           ruleEventsDb->getField("STARTTIME")->getDbName(),
                           ruleEventsDb->getField("CHANNELID")->getDbName());

   status += selectRuleEvents->prepare();

   return status;
}

int cEpgHttpd::exitRulesDb()
{
   delete selectRules;        selectRules = nullptr;
   delete selectRuleEvents;   selectRuleEvents = nullptr;
   delete ruleEventsDb;       ruleEventsDb = nullptr;
   delete rulesDb;            rulesDb = nullptr;

   return done;
}

//***************************************************************************
// Load
//***************************************************************************

std::vector<cEpgRule> cEpgHttpd::loadEpgRules()
{
   std::vector<cEpgRule> rules;

   rulesDb->clear();

   for (int f = selectRules->find(); f; f = selectRules->fetch())
      rules.push_back(ruleOfRow(rulesDb->getRow()));

   selectRules->freeResult();

   return rules;
}

//***************************************************************************
// For Each Rule Event - with the data of the provider
//  - withDvb: there are 10 times more DVB events, read them only if a rule needs them
//***************************************************************************

int cEpgHttpd::forEachRuleEvent(bool withDvb, std::function<void(const cEpgRuleEvent& event)> call)
{
   int count {0};

   ruleEventsDb->clear();
   ruleSkipSource.setValue(withDvb ? "-" : "vdr");

   for (int f = selectRuleEvents->find(); f; f = selectRuleEvents->fetch())
   {
      cEpgRuleEvent e = ruleEventOfRow(ruleEventsDb->getRow());
      const int mask = ruleEventsDb->getIntValue("RULEFLG");

      if (mask & rfTitle)
         e.title = ruleEventsDb->getStrValue("ORIGTITLE");

      if (mask & rfShortText)
         e.shortText = ruleEventsDb->getStrValue("ORIGSHORTTEXT");

      if (mask & rfDescription)
         e.description = ruleEventsDb->getStrValue("ORIGLONGDESCRIPTION");

      call(e);
      count++;
   }

   selectRuleEvents->freeResult();

   return count;
}

//***************************************************************************
// Json Helper
//***************************************************************************

static json_t* rule2Json(const cEpgRule& r)
{
   json_t* o = json_object();

   json_object_set_new(o, "id", json_integer(r.id));
   json_object_set_new(o, "active", json_boolean(r.active));
   json_object_set_new(o, "name", json_string(r.name.c_str()));
   json_object_set_new(o, "sources", json_string(r.sources.c_str()));
   json_object_set_new(o, "channels", json_string(r.channels.c_str()));
   json_object_set_new(o, "condfield", json_string(r.condField.c_str()));
   json_object_set_new(o, "condpattern", json_string(r.condPattern.c_str()));
   json_object_set_new(o, "condflags", json_string(r.condFlags.c_str()));
   json_object_set_new(o, "field", json_string(r.field.c_str()));
   json_object_set_new(o, "pattern", json_string(r.pattern.c_str()));
   json_object_set_new(o, "flags", json_string(r.flags.c_str()));
   json_object_set_new(o, "substitute", json_boolean(r.substitute));
   json_object_set_new(o, "replacement", json_string(r.replacement.c_str()));

   return o;
}

// the part around the first difference, the descriptions are too long to deliver them completely

static void shorten(std::string& a, std::string& b)
{
   const size_t before {60};
   const size_t max {300};
   size_t from = std::mismatch(a.begin(), a.begin() + std::min(a.length(), b.length()), b.begin()).first - a.begin();

   from = from > before ? from - before : 0;

   auto cut = [&](std::string& s)
   {
      auto isInside = [&](size_t p) { return p < s.length() && (s[p] & 0xC0) == 0x80; };   // of a UTF-8 character
      size_t begin = std::min(from, s.length());

      while (begin && isInside(begin))
         begin--;

      size_t end = std::min(begin + max, s.length());

      while (isInside(end))
         end++;

      s = (begin ? "…" : "") + s.substr(begin, end - begin) + (end < s.length() ? "…" : "");
   };

   cut(a);
   cut(b);
}

//***************************************************************************
// Do EPG Rules
//***************************************************************************

int cEpgHttpd::doEpgRules(MHD_Connection* tcp, json_t* obj)
{
   long int version {0};
   std::map<long,int> counts;
   std::set<std::string> sources;
   std::vector<std::string> errors;
   cEpgRules epgRules;

   getParameter("epgd", "epgRulesVersion", version);

   const std::vector<cEpgRule> rules = loadEpgRules();

   epgRules.set(rules, errors);

   // number of events changed by the rules

   if (!epgRules.empty())
   {
      forEachRuleEvent(epgRules.hasSource("vdr"), [&](const cEpgRuleEvent& event)
      {
         std::set<long> used;
         cEpgRuleEvent e = event;

         epgRules.apply(e, &used);

         for (long id : used)
            counts[id]++;
      });
   }

   mapDb->clear();

   json_t* oSources = json_array();
   json_t* oRules = json_array();

   cDbStatement selectSources(mapDb);

   selectSources.build("select distinct ");
   selectSources.bind("SOURCE", cDBS::bndOut);
   selectSources.build(" from %s where %s != 'vdr' order by %s", mapDb->TableName(),
                       mapDb->getField("SOURCE")->getDbName(), mapDb->getField("SOURCE")->getDbName());

   if (selectSources.prepare() == success)
   {
      for (int f = selectSources.find(); f; f = selectSources.fetch())
         json_array_append_new(oSources, json_string(mapDb->getStrValue("SOURCE")));

      selectSources.freeResult();
   }

   for (const auto& r : rules)
   {
      json_t* o = rule2Json(r);

      json_object_set_new(o, "count", json_integer(counts[r.id]));
      json_array_append_new(oRules, o);
   }

   json_object_set_new(obj, "version", json_integer(version));
   json_object_set_new(obj, "sources", oSources);
   json_object_set_new(obj, "rules", oRules);

   return MHD_HTTP_OK;
}

//***************************************************************************
// Check the List of the Request
//***************************************************************************

int cEpgHttpd::rulesOfRequest(json_t* jInData, std::vector<cEpgRule>& rules, json_t* response)
{
   static const char* alnum = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
   const size_t maxRules {1000};
   json_t* jRules = json_object_get(jInData, "rules");
   size_t index;
   json_t* o;

   if (!json_is_array(jRules))
      return buildResponse(response, MHD_HTTP_BAD_REQUEST, "Error: Got unexpected json object");

   if (json_array_size(jRules) > maxRules)
      return buildResponse(response, MHD_HTTP_BAD_REQUEST, "Zu viele EPG-Regeln, erlaubt sind %zu", maxRules);

   // comma separated list, blanks are removed

   auto isValidList = [](std::string& list, const char* extra)
   {
      list.erase(std::remove(list.begin(), list.end(), ' '), list.end());
      return list.find_first_not_of(std::string(alnum) + extra + ",") == std::string::npos;
   };

   json_array_foreach(jRules, index, o)
   {
      cEpgRule r;
      std::string error;

      r.id = index + 1;                  // position, only to assign the results
      r.pos = index + 1;
      r.active = json_is_true(json_object_get(o, "active"));
      r.name = getStringFromJson(o, "name", "");
      r.sources = getStringFromJson(o, "sources", "");
      r.channels = getStringFromJson(o, "channels", "");
      r.condField = getStringFromJson(o, "condfield", "");
      r.condPattern = getStringFromJson(o, "condpattern", "");
      r.condFlags = getStringFromJson(o, "condflags", "");
      r.field = getStringFromJson(o, "field", "");
      r.pattern = getStringFromJson(o, "pattern", "");
      r.flags = getStringFromJson(o, "flags", "");
      r.substitute = json_is_true(json_object_get(o, "substitute"));
      r.replacement = getStringFromJson(o, "replacement", "");

      if (r.name.find_first_not_of(' ') == std::string::npos)
         return buildResponse(response, MHD_HTTP_BAD_REQUEST, "Die EPG-Regel %zu hat keinen Namen", index + 1);

      const std::pair<const char*, const std::string&> texts[] =
      {
         { "NAME", r.name }, { "SOURCES", r.sources }, { "CHANNELS", r.channels },
         { "CONDFIELD", r.condField }, { "CONDPATTERN", r.condPattern }, { "CONDFLAGS", r.condFlags },
         { "FIELD", r.field }, { "PATTERN", r.pattern }, { "FLAGS", r.flags }, { "REPLACEMENT", r.replacement }
      };

      for (const auto& [field, value] : texts)
      {
         if (value.length() > (size_t)rulesDb->getField(field)->getSize())
            return buildResponse(response, MHD_HTTP_BAD_REQUEST, "EPG-Regel '%.100s': Der Text ist zu lang (%s, erlaubt sind %d Bytes)",
                                 r.name.c_str(), field, rulesDb->getField(field)->getSize());
      }

      if (!isValidList(r.sources, "_-") || r.sources.find_first_not_of(',') == std::string::npos)
         return buildResponse(response, MHD_HTTP_BAD_REQUEST, "EPG-Regel '%s': Ungültige EPG-Quelle '%s'",
                              r.name.c_str(), r.sources.c_str());

      if (!isValidList(r.channels, ".-"))
         return buildResponse(response, MHD_HTTP_BAD_REQUEST, "EPG-Regel '%s': Ungültige Kanal-ID '%s'",
                              r.name.c_str(), r.channels.c_str());

      if (cEpgRules::check(r, error) != success)
         return buildResponse(response, MHD_HTTP_BAD_REQUEST, "EPG-Regel '%s': %s", r.name.c_str(), error.c_str());

      rules.push_back(r);
   }

   return MHD_HTTP_OK;
}

//***************************************************************************
// Save EPG Rules
//  - replace all rules, the epgd applies them to the loaded events
//
//  { "version": <version the changes are based on>, "rules": [ { ... }, ... ] }
//***************************************************************************

int cEpgHttpd::saveEpgRules(json_t* jInData, json_t* response)
{
   std::vector<cEpgRule> rules;
   long int version {0};
   int state = rulesOfRequest(jInData, rules, response);

   if (state != MHD_HTTP_OK)
      return state;

   // try them, a pattern which is too expensive would block the epgd and this page

   cEpgRules epgRules;
   std::vector<std::string> errors;

   epgRules.set(rules, errors);
   forEachRuleEvent(epgRules.hasSource("vdr"), [&](const cEpgRuleEvent& event) { cEpgRuleEvent e = event; epgRules.apply(e); });

   if (!epgRules.tooExpensive().empty())
      return buildResponse(response, MHD_HTTP_BAD_REQUEST, "EPG-Regel %s. Bitte vereinfachen, z.B. mit ^ am Anfang",
                           epgRules.tooExpensive().front().c_str());

   connection->startTransaction();

   getParameter("epgd", "epgRulesVersion", version);

   if (version != (long)json_integer_value(json_object_get(jInData, "version")))
   {
      connection->rollback();
      return buildResponse(response, MHD_HTTP_CONFLICT, "Die EPG-Regeln wurden inzwischen geändert, bitte die Seite neu laden");
   }

   int status = rulesDb->deleteWhere("1 = 1");

   for (const auto& r : rules)
   {
      if (status != success)
         break;

      rulesDb->clear();
      rulesDb->setValue("POS", r.pos);
      rulesDb->setValue("ACTIVE", (int)r.active);
      rulesDb->setValue("NAME", r.name.c_str());
      rulesDb->setValue("SOURCES", r.sources.c_str());
      rulesDb->setValue("CHANNELS", r.channels.c_str());
      rulesDb->setValue("CONDFIELD", r.condField.c_str());
      rulesDb->setValue("CONDPATTERN", r.condPattern.c_str());
      rulesDb->setValue("CONDFLAGS", r.condFlags.c_str());
      rulesDb->setValue("FIELD", r.field.c_str());
      rulesDb->setValue("PATTERN", r.pattern.c_str());
      rulesDb->setValue("FLAGS", r.flags.c_str());
      rulesDb->setValue("SUBSTITUTE", (int)r.substitute);
      rulesDb->setValue("REPLACEMENT", r.replacement.c_str());

      status = rulesDb->insert();
   }

   // always a new version, also if saved twice within a second

   version = std::max((long)time(0), version + 1);

   if (status == success)
      status = setParameter("epgd", "epgRulesVersion", version);

   if (status != success || connection->commit() != success)
   {
      connection->rollback();
      return buildResponse(response, MHD_HTTP_INTERNAL_SERVER_ERROR, "Die EPG-Regeln konnten nicht gespeichert werden");
   }

   tell(eloInfo, "Stored %zu EPG rules", rules.size());

   // if the epgd isn't running it applies the rules with its next start

   json_object_set_new(response, "version", json_integer(version));
   json_object_set_new(response, "triggered", json_boolean(triggerEpgd(SIGURG) == success));

   return buildResponse(response, MHD_HTTP_OK, "stored");
}

//***************************************************************************
// Check EPG Rules
//  - what would be changed at the loaded events by the rules of the request, compared
//    with the stored ones, both applied to the data of the provider. Stores nothing
//***************************************************************************

int cEpgHttpd::checkEpgRules(json_t* jInData, json_t* response)
{
   const size_t maxExamples {100};
   std::vector<cEpgRule> rules;
   std::vector<std::string> errors;
   std::map<std::string,int> timers;
   cEpgRules actual, requested;
   int changed {0};
   int changedTimers {0};
   int state = rulesOfRequest(jInData, rules, response);

   if (state != MHD_HTTP_OK)
      return state;

   if (json_is_true(json_object_get(jInData, "validate")))       // check the rules only
      return MHD_HTTP_OK;

   actual.set(loadEpgRules(), errors);
   requested.set(rules, errors);

   // the planned timers of the events

   auto keyOf = [](cDbTable* table, const char* id)
   { return std::to_string(table->getIntValue(id)) + "/" + table->getStrValue("CHANNELID"); };

   cDbStatement selectTimers(timerDb);

   selectTimers.build("select ");
   selectTimers.bind("EVENTID", cDBS::bndOut);
   selectTimers.bind("CHANNELID", cDBS::bndOut, ", ");
   selectTimers.build(" from %s where ifnull(%s, 'P') in ('P','U') and %s = 1 and %s > 0",      // 'U': change isn't taken by the VDR yet
                      timerDb->TableName(), timerDb->getField("STATE")->getDbName(),
                      timerDb->getField("ACTIVE")->getDbName(), timerDb->getField("EVENTID")->getDbName());

   timerDb->clear();

   if (selectTimers.prepare() == success)
   {
      for (int f = selectTimers.find(); f; f = selectTimers.fetch())
         timers[keyOf(timerDb, "EVENTID")]++;

      selectTimers.freeResult();
   }

   json_t* oExamples = json_array();

   int events = forEachRuleEvent(actual.hasSource("vdr") || requested.hasSource("vdr"), [&](const cEpgRuleEvent& event)
   {
      cEpgRuleEvent a = event;
      cEpgRuleEvent b = event;
      bool isChanged {false};

      actual.apply(a);
      requested.apply(b);

      auto compare = [&](const char* field, std::string before, std::string after)
      {
         if (before == after)
            return;

         isChanged = true;

         if (json_array_size(oExamples) >= maxExamples)
            return;

         json_t* o = json_object();

         shorten(before, after);

         json_object_set_new(o, "channel", json_string(event.channelId.c_str()));
         json_object_set_new(o, "starttime", json_integer(ruleEventsDb->getIntValue("STARTTIME")));
         json_object_set_new(o, "title", json_string(a.title.c_str()));
         json_object_set_new(o, "field", json_string(field));
         json_object_set_new(o, "before", json_string(before.c_str()));
         json_object_set_new(o, "after", json_string(after.c_str()));
         json_array_append_new(oExamples, o);
      };

      auto rating = [](int r) { return r == na ? std::string() : std::to_string(r); };

      compare("title", a.title, b.title);
      compare("shorttext", a.shortText, b.shortText);
      compare("description", a.description, b.description);
      compare("genre", a.genre, b.genre);
      compare("country", a.country, b.country);
      compare("year", a.year, b.year);
      compare("contents", a.contents, b.contents);
      compare("rating", rating(a.rating), rating(b.rating));

      if (isChanged)
      {
         auto it = timers.find(keyOf(ruleEventsDb, "MASTERID"));

         changed++;
         changedTimers += it != timers.end() ? it->second : 0;
      }
   });

   json_t* oWarnings = json_array();

   for (const auto& w : requested.takeWarnings())
      json_array_append_new(oWarnings, json_string(w.c_str()));

   json_object_set_new(response, "events", json_integer(events));
   json_object_set_new(response, "changed", json_integer(changed));
   json_object_set_new(response, "timers", json_integer(changedTimers));
   json_object_set_new(response, "examples", oExamples);
   json_object_set_new(response, "warnings", oWarnings);

   return MHD_HTTP_OK;
}

//***************************************************************************
// Import EPG Rules - read the text of a regexp.conf, stores nothing
//***************************************************************************

int cEpgHttpd::importEpgRules(json_t* jInData, json_t* response)
{
   json_t* oLines = json_array();

   for (const auto& line : parseRegexpConf(getStringFromJson(jInData, "text", "")))
   {
      json_t* o = json_object();

      json_object_set_new(o, "line", json_integer(line.line));
      json_object_set_new(o, "text", json_string(line.text.c_str()));
      json_object_set_new(o, "ok", json_boolean(line.ok));
      json_object_set_new(o, "error", json_string(line.error.c_str()));

      if (line.ok)
         json_object_set_new(o, "rule", rule2Json(line.rule));

      json_array_append_new(oLines, o);
   }

   json_object_set_new(response, "lines", oLines);

   return MHD_HTTP_OK;
}
