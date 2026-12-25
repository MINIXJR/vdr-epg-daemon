/*
 * driver.cc - runs the timer jobs of epgd (search timers, distribution, conflict check) against
 *    a test database, without fetching any EPG
 *
 *   driver <confdir> <host> <port> <name> <user> <password> <command ...>
 *
 *   search      check the timers and run the search timers
 *   distribute  move timers
 *   mail        check the conflicts like for the mail, prints the number of reported ones
 *
 * See the README file for copyright information
 *
 */

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "lib/config.h"
#include "lib/python.h"
#include "lib/searchtimer.h"

const char* logPrefix = "";
const char* confDir = "";

class cDriver : public cFrame
{
   public:

      int init()                   { return initDb(); }
      int exit()                   { return exitDb(); }

      int __attribute__ ((format(printf, 5, 6))) message(int, char type, const char*, const char* format, ...) override
      {
         va_list ap;

         va_start(ap, format);
         printf("message %c: ", type);
         vprintf(format, ap);
         printf("\n");
         va_end(ap);

         return success;
      }

      int atConfigItem(const char*, const char*) override { return success; }

   private:

      cDbConnection* connection {};
      int initDb()                 { connection = new cDbConnection(); return cParameters::initDb(connection); }
      int exitDb()                 { cParameters::exitDb(); delete connection; return success; }
};

int main(int argc, char** argv)
{
   if (argc < 8 || atoi(argv[3]) == 3306)
   {
      fprintf(stderr, "usage: driver <confdir> <host> <port, never 3306> <name> <user> <password> <command ...>\n");
      return 2;
   }

   cEpgConfig::logstdout = yes;
   cEpgConfig::eloquence = (Eloquence)(getenv("ELO") ? strtol(getenv("ELO"), nullptr, 0) : eloError);

   cDbConnection::init();
   cDbConnection::setEncoding("utf8");
   cDbConnection::setHost(argv[2]);
   cDbConnection::setPort(atoi(argv[3]));
   cDbConnection::setName(argv[4]);
   cDbConnection::setUser(argv[5]);
   cDbConnection::setPass(argv[6]);
   cDbConnection::setConfPath(argv[1]);

   std::string dictionary = std::string(argv[1]) + "/epg.dat";

   if (dbDict.in(dictionary.c_str()) != success)
      return 2;

   Python::initGlobal();

   int status {0};

   {
      cDriver driver;

      if (driver.init() != success)
         return 2;

      cSearchTimer search(&driver);

      if (search.init(argv[1]) != success || search.initDb() != success)
         return 2;

      for (int i = 7; i < argc; i++)
      {
         if (strcmp(argv[i], "search") == 0)
         {
            search.checkTimers();
            search.updateSearchTimers(yes, "test");
            search.reportRejectedTimers();
         }
         else if (strcmp(argv[i], "distribute") == 0)
            printf("changes: %d\n", search.distributeTimers());
         else if (strcmp(argv[i], "mail") == 0)
         {
            std::string body;

            printf("reported: %d\n", search.checkTimerConflicts(body));
         }
         else
            status = 2;
      }

      search.exitDb();
      driver.exit();
   }

   Python::exitGlobal();
   cDbConnection::exit();
   printf("done\n");

   return status;
}
