/*
 * configuration.c
 *
 * See the README file for copyright information and how to reach the author.
 *
 */

#include <sstream>

#include "configuration.h"

time_t cSystemNotification::lastWatchdogAt = time(0);
const char* cSystemNotification::pidfile = "";

//***************************************************************************
// Class cSystemNotification
//***************************************************************************

cSystemNotification::cSystemNotification()
   : cThread("SystemNotification", yes)
{
   interval = 0;
   stop = no;
}

//***************************************************************************
// System Watchdog Check / notify
//***************************************************************************

void cSystemNotification::check(int force)
{
   if (interval && (force || lastWatchdogAt <= time(0) - interval))
   {
      // notify all 'n' seconds

      notify(evKeepalive);
      lastWatchdogAt = time(0);
   }
}

//***************************************************************************
// Start / Stop notification thread
//***************************************************************************

int cSystemNotification::startNotifyThread(int timeout)
{
   threadTimeout = timeout;
   Start(yes);
   return success;
}

int cSystemNotification::stopNotifyThread()
{
   stop = yes;
   sysWaitCondition.Broadcast();
   Cancel(3);
   return success;
}

//***************************************************************************
// action
//***************************************************************************

void cSystemNotification::action()
{
   cMyMutex mutex;
   time_t timeoutAt = time(0) + threadTimeout;

   stop = no;
   mutex.Lock();

   while (time(0) < timeoutAt && Running() && !stop)
   {
      // tell(0, "loop ...");

      sysWaitCondition.TimedWait(mutex, interval*1000);

      if (!stop)
         check();
   }

   if (time(0) >= timeoutAt)
      tell(eloWarning, "Warning: Ending notification thread, timeout reached!");
}

//***************************************************************************
// Notify System Deamon :o :(
//***************************************************************************

int cSystemNotification::notify(int event, const char* format, ...)
{
#ifdef USESYSD
   char* message {};
   char* tmp {};
   va_list ap;

   if (isEmpty(format))
      format = "";

   va_start(ap, format);
   vasprintf(&tmp, format, ap);

   switch (event)
   {
      case evStatus:    asprintf(&message, "%s", tmp);               break;
      case evStopping:  asprintf(&message, "STOPPING=1\n%s", tmp);   break;
      case evReady:     asprintf(&message, "READY=1\nSTATUS=Ready\nMAINPID=%d\n%s", getpid(), tmp);  break;
      case evKeepalive: asprintf(&message, "WATCHDOG=1\n%s", tmp);   break;
   }

   tell(event == evKeepalive ? eloDetail : eloInfo, "Calling sd_notify(%s)", message);
   sd_notify(0, message);

   free(tmp);
   free(message);
#endif

   // handle pidfile at evReady / evStopping

   if (!isEmpty(pidfile))
   {
      if (event == evReady)
      {
         FILE* f = fopen(pidfile, "w");

         if (f)
         {
            pid_t pid = getpid();
            tell(eloInfo, "Creating pidfile '%s'; pid %d", pidfile, pid);
            fprintf(f, "%d\n", pid);
            fclose(f);
         }
         else
            tell("Error: Can't create pid file '%s' error was (%d) '%s'", pidfile, errno, strerror(errno));
      }
      else if (event == evStopping)
      {
         if (fileExists(pidfile))
         {
            tell(eloInfo, "Removing pidfile '%s'", pidfile);
            removeFile(pidfile);
         }
      }
   }

   return done;
}

//***************************************************************************
// Get Watchdog State
//***************************************************************************

int cSystemNotification::getWatchdogState(int minInterval)
{
   interval = 0;

#ifdef USESYSD

#  ifdef SYSDWDIFO
   uint64_t us = 0;
   int sec;

   if (sd_watchdog_enabled(0, &us) > 0 && us > 0)
   {
      sec = us / tmeUsecondsPerSecond;

      if (sec < minInterval*2)
      {
         tell(eloWarning, "Warning: Systemd watchdog configured to (%ds) but min %ds are required,"
              "  ignoring watchdog", sec, minInterval * 2);
         return no;
      }

      interval = sec / 2;

      tell(eloInfo, "Info: Systemd watchdog request interval of at least(%ds), using (%ds) now!", sec, interval);

      return yes;
   }

   tell(eloInfo, "Info: Systemd watchdog not configured, epgd won't be sending keep-alive messages!");

#  else
   interval = defaultInterval;
   return yes;
#  endif

#else
   tell(1, "Info: Systemd support not enabled, epgd won't be sending notifications!");
#endif

   return no;
}

//***************************************************************************
// Class Frame
//***************************************************************************

//***************************************************************************
// Send Mail
//***************************************************************************

int cFrame::sendMail(const char* mimeType, const char* receivers,
                     const char* subject, const char* body)
{
   char mailScript[255+TB] = "";

   getParameter("epgd", "mailScript", mailScript);

   if (isEmpty(mailScript) || isEmpty(receivers))
      return done;

   tell(eloInfo, "Send mail '%s' with [%s] to '%s' (%s)", subject, body, receivers, mimeType);

   execMailScript(mailScript, subject, body, mimeType, receivers);

   return success;
}

//***************************************************************************
// Exec Mail Script
//  - subject, body (e.g. titles of the EPG) and receivers never reach the
//    shell unquoted
//  - each receiver (list separated by blanks or commas) must be a plain address,
//    the mail command takes '-x' as option, '|x' as program and '/x' as file
//  - returns the result of the script or -1 if it wasn't started
//***************************************************************************

static bool isMailAddress(const std::string& address)
{
   const char* allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._%+=@-";

   return !address.empty() && isalnum((unsigned char)address[0]) && address.find_first_not_of(allowed) == std::string::npos;
}

static std::string withoutControls(std::string value)      // no additional mail header by a line break
{
   for (char& c : value)
      if (iscntrl((unsigned char)c))
         c = ' ';

   return value;
}

static std::string shellQuote(const std::string& value)
{
   std::string result = "'";

   for (char c : value)
   {
      if (c == '\'')
         result += "'\\''";
      else
         result += c;
   }

   return result + "'";
}

int cFrame::execMailScript(const char* script, const char* subject, const char* body, const char* mimeType, const char* receivers)
{
   std::string command = std::string(script) + " " + shellQuote(withoutControls(subject)) + " " + shellQuote(body)
      + " " + shellQuote(withoutControls(mimeType));
   std::istringstream list(receivers);
   std::string word;
   int count {0};

   // each word of the list stays an own argument of the script

   while (list >> word)
   {
      std::istringstream parts(word);
      std::string address;
      std::string addresses;

      while (std::getline(parts, address, ','))
      {
         if (address.empty())
            continue;

         if (!isMailAddress(address))         // don't block the mail of the other users
         {
            tell("Error: Ignoring invalid mail receiver '%s'", address.c_str());
            continue;
         }

         addresses += (addresses.empty() ? "" : ",") + address;
      }

      if (addresses.empty())
         continue;

      command += " " + shellQuote(addresses);
      count++;
   }

   if (!count)
   {
      tell("Error: No valid mail receiver");
      return -1;
   }

   int res = system(command.c_str());

   if (res == -1)
      tell("Error: Command '%s' failed, can't fork process, result was (%s)", script, strerror(errno));
   else if (res)
      tell("Error: Result of command '%s' was (%d)", script, res);

   return res;
}
