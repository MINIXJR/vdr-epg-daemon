/*
 * tccfit.c
 *
 * See the README file for copyright information
 *
 */

#include <strings.h>

#include <set>

#include "tccfit.h"

//***************************************************************************
// Eval Fit
//  - like the conflict check a problem can only arise when a timer starts,
//    therefore the start of 'timer' and every start of a timer of the VDR
//    while 'timer' runs is checked with the timers running at this time
//***************************************************************************

cTccFit evalFit(const cTccVdr& vdr, cTunerCheck& tuners, const cTccTimer& timer,
                const std::vector<cTccTimer>& vdrTimers, long ignoreId)
{
   cTccFit fit;

   fit.vdrUuid = vdr.uuid;
   fit.vdrName = vdr.name;
   fit.wakeup = !vdr.running;

   for (const auto& t : vdrTimers)
   {
      if (t.id != ignoreId && t.id != timer.id && t.startTime < timer.endTime && timer.startTime < t.endTime)
         fit.load++;
   }

   if (!tuners.hasDevices())
   {
      fit.reason = "devices";
      return fit;
   }

   std::vector<time_t> points {timer.startTime};

   for (const auto& t : vdrTimers)
   {
      if (t.id != ignoreId && t.startTime > timer.startTime && t.startTime < timer.endTime)
         points.push_back(t.startTime);
   }

   for (const auto point : points)
   {
      std::set<std::string> parallel;
      std::set<std::string> involved;

      for (const auto& t : vdrTimers)
      {
         if (t.id != ignoreId && t.startTime <= point && point < t.endTime)
            parallel.insert(t.channelId);
      }

      cTunerCheck::Result result = tuners.check(timer.channelId, parallel, involved);

      if (result == cTunerCheck::trOk)
         continue;

      fit.reason = result == cTunerCheck::trUnknownChannel ? "channel"
         : result == cTunerCheck::trConflict ? "conflict" : "livetuner";

      for (const auto& t : vdrTimers)
      {
         if (t.id != ignoreId && t.startTime <= point && point < t.endTime && involved.count(t.channelId))
            fit.conflicting.push_back(t);
      }

      return fit;
   }

   // an off VDR is woken up by epgd only if the timer allows it and the VDR has a MAC

   if (!vdr.running && ((timer.wakeupHours != na && timer.wakeupHours <= 0) || !vdr.hasMac))
   {
      fit.reason = "wakeup";
      return fit;
   }

   fit.fits = true;

   return fit;
}

//***************************************************************************
// Is Running
//***************************************************************************

bool isRunning(const cTccTimer& timer, time_t now)
{
   return timer.recording || timer.startTime <= now;
}

//***************************************************************************
// Eval Move
//***************************************************************************

cTccFit evalMove(const cTccVdr& vdr, cTunerCheck& tuners, const cTccTimer& timer,
                 const std::vector<cTccTimer>& vdrTimers, time_t now)
{
   if (!isRunning(timer, now))
      return evalFit(vdr, tuners, timer, vdrTimers, timer.id);

   cTccFit fit;

   fit.vdrUuid = vdr.uuid;
   fit.vdrName = vdr.name;
   fit.wakeup = !vdr.running;
   fit.reason = "running";

   return fit;
}

//***************************************************************************
// Solves Conflict
//  - check() of each running channel against the others, a set which can't
//    be received leads to at least one result which isn't trOk
//  - channels the VDR doesn't receive are ignored as by the conflict check
//  - conservative: another conflict at the same time, independent of the
//    removed timer, also leads to false
//***************************************************************************

bool solvesConflict(cTunerCheck& tuners, const cTccConflict& conflict,
                    const std::vector<cTccTimer>& vdrTimers, long withoutId)
{
   std::set<std::string> running;

   for (const auto& t : vdrTimers)
   {
      if (t.id != withoutId && t.startTime <= conflict.startTime && conflict.startTime < t.endTime
          && tuners.isKnown(t.channelId))
         running.insert(t.channelId);
   }

   for (const auto& channelId : running)
   {
      std::set<std::string> parallel {running};
      std::set<std::string> involved;

      parallel.erase(channelId);

      if (tuners.check(channelId, parallel, involved) != cTunerCheck::trOk)
         return false;
   }

   return true;
}

//***************************************************************************
// Count Overlapping
//***************************************************************************

int countOverlapping(const cTccTimer& timer, const std::vector<cTccTimer>& vdrTimers)
{
   int count {0};

   for (const auto& t : vdrTimers)
   {
      if (t.id != timer.id && t.startTime < timer.endTime && timer.startTime < t.endTime)
         count++;
   }

   return count;
}

//***************************************************************************
// VDR Rank
//***************************************************************************

static std::string trimmed(const std::string& s)
{
   const char* blanks = " \t";
   size_t first = s.find_first_not_of(blanks);

   if (first == std::string::npos)
      return "";

   return s.substr(first, s.find_last_not_of(blanks) - first + 1);
}

int vdrRank(const char* order, const char* vdrName)
{
   if (!order || !vdrName)
      return INT_MAX;

   std::string name = trimmed(vdrName);

   if (name.empty())
      return INT_MAX;

   std::string list = order;
   size_t start {0};

   for (int rank = 0; ; rank++)
   {
      size_t end = list.find(',', start);

      if (strcasecmp(trimmed(list.substr(start, end == std::string::npos ? std::string::npos : end - start)).c_str(),
                     name.c_str()) == 0)
         return rank;

      if (end == std::string::npos)
         break;

      start = end + 1;
   }

   return INT_MAX;
}

//***************************************************************************
// Proposal Before
//***************************************************************************

bool proposalBefore(const cTccCandidate& a, const cTccCandidate& b)
{
   if (a.fromAny != b.fromAny)
      return a.fromAny;

   if (a.rank != b.rank)
      return a.rank < b.rank;

   if (a.running != b.running)
      return a.running;

   return a.load < b.load;
}
