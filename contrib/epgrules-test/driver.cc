/*
 * driver.cc - runs single steps of epgd against a test database, without fetching any EPG
 *
 *   driver <confdir> <command> [<args>]
 *
 *   init                                          create/alter the tables only
 *   parse <source> <channel> <eventid> <xml> ...  store events like the plugins, 4 args each
 *   check                                         apply changed rules, prints the number of changed events
 *   update                                        like the main loop before the next import
 *   search                                        run all search timers
 *   search-late                                   the same, the rules can't be applied for a long time
 *   search-standby                                the same, the VDRs are in standby
 *   retry                                         the same three times, the wait time is over before the last one
 *   late <sql>                                    the same, twice with the statement in between
 *   cleanup                                       remove old events and fileref entries like before an import
 *   import <regexp.conf>                          replace all rules by the ones of the file
 *
 * See the README file for copyright information
 *
 */

#include <fstream>
#include <sstream>
#include <iomanip>
#include <iostream>
#include <regex>
#include <map>
#include <set>
#include <vector>
#include <string>
#include <functional>
#include <list>

#define private public
#include "epgd.h"
#undef private

const char* logPrefix = "";
const char* confDir = "";

static int store(cEpgd& epgd, const char* source, const char* channel, const char* id, const char* text)
{
   std::string xml = std::string("<event>") + text + "</event>";
   xmlDocPtr doc = xmlReadMemory(xml.c_str(), xml.length(), "event.xml", 0, 0);

   if (!doc)
      return fail;

   epgd.eventsDb->clear();
   epgd.eventsDb->setBigintValue("EVENTID", atoll(id));
   epgd.eventsDb->setValue("CHANNELID", channel);

   int insert = !epgd.eventsDb->find();

   epgd.eventsDb->setValue("SOURCE", source);
   epgd.eventsDb->setValue("FILEREF", "test");
   epgd.parseEvent(epgd.eventsDb->getRow(), xmlDocGetRootElement(doc));

   if (insert)
   {
      epgd.eventsDb->setValue("VERSION", 0xFF);
      epgd.eventsDb->setValue("TABLEID", 0L);
      epgd.eventsDb->setValue("USEID", 0L);
      epgd.eventsDb->setCharValue("UPDFLG", 'A');
      epgd.eventsDb->insert();
   }
   else
      epgd.eventsDb->update();

   epgd.eventsDb->reset();
   xmlFreeDoc(doc);

   return success;
}

int main(int argc, char** argv)
{
   if (argc < 3)
      return 2;

   confDir = argv[1];

   EpgdConfig.logstdout = yes;
   EpgdConfig.argEloquence = (Eloquence)(getenv("ELO") ? strtol(getenv("ELO"), nullptr, 0) : eloError | eloWarning);
   EpgdConfig.eloquence = EpgdConfig.argEloquence;

   cEpgd epgd;
   std::string cmd = argv[2];

   if (epgd.init() != success || cDbConnection::getPort() == 3306)
      return 2;

   if (cmd == "parse")
   {
      for (int i = 3; i + 3 < argc; i += 4)
         if (store(epgd, argv[i], argv[i+1], argv[i+2], argv[i+3]) != success)
            return 1;
   }
   else if (cmd == "check" || cmd == "update")
      printf("changed: %d\n", epgd.checkEpgRules(cmd == "update"));

   else if (cmd == "late" && argc > 3)       // <sql>, executed between two runs of the search timers
   {
      epgd.updateSearchTimers(yes, "test");
      epgd.connection->query("%s", argv[3]);
      epgd.updateSearchTimers(yes, "test");
   }

   else if (cmd == "cleanup")
      return epgd.cleanupEvents() == success ? 0 : 1;

   else if (cmd == "search")
      epgd.updateSearchTimers(yes, "test");

   else if (cmd == "search-late")
   {
      epgd.rulesFailedAt = time(0) - tmeSecondsPerDay;
      epgd.updateSearchTimers(yes, "test");
   }

   else if (cmd == "search-standby")
   {
      epgd.setState(cEpgdState::esStandby);
      epgd.updateSearchTimers(yes, "test");
   }

   else if (cmd == "retry")
   {
      for (int i = 0; i < 3; i++)
      {
         if (i == 2)
            epgd.rulesRetryAt = time(0);

         epgd.updateSearchTimers(yes, "test");
         epgd.connection->query("%s", "select if(max(lastrun) > 0, 1, 0) from searchtimers");

         if (MYSQL_RES* res = mysql_store_result(epgd.connection->getMySql()))
         {
            MYSQL_ROW r = mysql_fetch_row(res);
            printf("lastrun %s\n", r ? r[0] : "?");
            mysql_free_result(res);
         }
      }
   }

   else if (cmd == "import" && argc > 3)
   {
      std::ifstream in(argv[3]);
      std::stringstream text;
      int pos {0};
      int failed {0};

      text << in.rdbuf();
      epgd.rulesDb->truncate();

      for (const auto& line : parseRegexpConf(text.str()))
      {
         const cEpgRule& r = line.rule;

         if (!line.error.empty())
         {
            failed++;
            continue;
         }

         epgd.rulesDb->clear();
         epgd.rulesDb->setValue("POS", ++pos);
         epgd.rulesDb->setValue("ACTIVE", (long)r.active);
         epgd.rulesDb->setValue("NAME", r.name.c_str());
         epgd.rulesDb->setValue("SOURCES", r.sources.c_str());
         epgd.rulesDb->setValue("CHANNELS", r.channels.c_str());
         epgd.rulesDb->setValue("CONDFIELD", r.condField.c_str());
         epgd.rulesDb->setValue("CONDPATTERN", r.condPattern.c_str());
         epgd.rulesDb->setValue("CONDFLAGS", r.condFlags.c_str());
         epgd.rulesDb->setValue("FIELD", r.field.c_str());
         epgd.rulesDb->setValue("PATTERN", r.pattern.c_str());
         epgd.rulesDb->setValue("FLAGS", r.flags.c_str());
         epgd.rulesDb->setValue("SUBSTITUTE", (long)r.substitute);
         epgd.rulesDb->setValue("REPLACEMENT", r.replacement.c_str());
         epgd.rulesDb->insert();
      }

      epgd.setParameter("epgd", "epgRulesVersion", (long)time(0));
      printf("imported: %d, errors: %d\n", pos, failed);
   }

   return 0;
}
