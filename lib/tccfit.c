/*
 * tccfit.c
 *
 * See the README file for copyright information
 *
 */

#include <strings.h>

#include <algorithm>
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

//***************************************************************************
// Add Timer
//***************************************************************************

void addTimer(cTccState& state, const std::string& vdrUuid, cTccTimer timer)
{
   std::vector<cTccTimer>& timers = state.timers[vdrUuid];

   timer.vdrUuid = vdrUuid;
   timer.vdrName = state.vdrs[vdrUuid].name;

   timers.insert(std::upper_bound(timers.begin(), timers.end(), timer,
                                  [](const cTccTimer& a, const cTccTimer& b) { return a.startTime < b.startTime; }),
                 timer);
}

//***************************************************************************
// Choose VDR
//***************************************************************************

std::string chooseVdr(cTccState& state, const cTccTimer& timer)
{
   enum Level { lvFits, lvLiveTuner, lvConflict };

   std::string best {"any"};
   int bestLevel {INT_MAX};
   cTccCandidate bestCandidate;
   cTccTimer t {timer};

   if (t.wakeupHours == na)
      t.wakeupHours = state.wakeupHours;

   for (const auto& v : state.vdrs)
   {
      const cTccVdr& vdr = v.second;

      if (!vdr.target || (!vdr.running && (!vdr.hasMac || t.wakeupHours <= 0)))
         continue;

      cTunerCheck& tuners = state.tuners[v.first];
      const std::vector<cTccTimer>& vdrTimers = state.timers[v.first];
      cTccFit fit = evalFit(vdr, tuners, t, vdrTimers, na);
      int level {lvFits};

      if (!fit.fits)
      {
         if (fit.reason != "livetuner" && fit.reason != "conflict")
            continue;

         // the reason is the one of the first problem, check if it's the live tuner only

         cTunerCheck withoutLive {tuners};

         withoutLive.setKeepLiveTuner(false);
         level = evalFit(vdr, withoutLive, t, vdrTimers, na).fits ? lvLiveTuner : lvConflict;
      }

      cTccCandidate candidate;

      candidate.rank = vdrRank(state.order.c_str(), vdr.name.c_str());
      candidate.running = vdr.running;
      candidate.load = fit.load;

      if (level < bestLevel || (level == bestLevel && proposalBefore(candidate, bestCandidate)))
      {
         best = v.first;
         bestLevel = level;
         bestCandidate = candidate;
      }
   }

   return best;
}

//***************************************************************************
// Find Conflicts
//***************************************************************************

std::vector<cTccConflict> findConflicts(cTccState& state)
{
   std::vector<cTccConflict> conflicts;

   for (const auto& vdr : state.timers)
   {
      const std::vector<cTccTimer>& timers = vdr.second;
      cTunerCheck& tuners = state.tuners[vdr.first];
      std::set<std::set<long>> found;

      if (!tuners.hasDevices())
         continue;

      for (const auto& timer : timers)
      {
         if (!tuners.isKnown(timer.channelId))
            continue;

         // the timers running at the start of this timer

         std::vector<const cTccTimer*> parallel;
         std::set<std::string> channelIds;

         for (const auto& t : timers)
         {
            if (t.startTime <= timer.startTime && timer.startTime < t.endTime)
            {
               parallel.push_back(&t);
               channelIds.insert(t.channelId);
            }
         }

         std::set<std::string> involved;
         cTunerCheck::Result result = tuners.check(timer.channelId, channelIds, involved);

         if (result == cTunerCheck::trOk || result == cTunerCheck::trUnknownChannel)
            continue;

         // the affected timers, only once if some of them start at the same time

         cTccConflict conflict;
         std::set<long> ids;

         for (const auto* t : parallel)
         {
            if (involved.count(t->channelId))
            {
               conflict.timers.push_back(*t);
               ids.insert(t->id);
            }
         }

         if (!found.insert(ids).second)
            continue;

         conflict.vdrUuid = vdr.first;
         conflict.vdrName = timer.vdrName;
         conflict.startTime = timer.startTime;
         conflict.kind = result == cTunerCheck::trNoLiveTuner ? cTccConflict::ckLiveTuner : cTccConflict::ckDevices;
         conflicts.push_back(conflict);
      }
   }

   return conflicts;
}

//***************************************************************************
// Can Move
//  - by its own state, independent of the target
//***************************************************************************

static bool canMove(const cTccTimer& timer, const std::set<long>& copied, time_t now)
{
   return timer.byEpgd && timer.assumed && timer.doneId > 0 && !isRunning(timer, now)
      && timer.startTime >= now + tccCheckInterval && !copied.count(timer.doneId);
}

static bool canWakeup(const cTccVdr& vdr, const cTccTimer& timer)
{
   return vdr.running || (vdr.hasMac && timer.wakeupHours > 0);
}

static void moveTimer(cTccState& state, const cTccTimer& timer, const std::string& toUuid)
{
   std::vector<cTccTimer>& from = state.timers[timer.vdrUuid];

   from.erase(std::remove_if(from.begin(), from.end(), [&timer](const cTccTimer& t) { return t.id == timer.id; }),
              from.end());
   addTimer(state, toUuid, timer);
}

//***************************************************************************
// Find Move
//  - of one timer which solves 'conflict', false if there is none
//***************************************************************************

static bool findMove(cTccState& state, const cTccConflict& conflict, const std::set<long>& copied,
                     time_t now, cTccMove& move)
{
   cTccCandidate best;
   bool found {false};

   for (const auto& timer : conflict.timers)
   {
      if (timer.wantedVdr != "any" || !canMove(timer, copied, now))
         continue;

      if (!solvesConflict(state.tuners[conflict.vdrUuid], conflict, state.timers[conflict.vdrUuid], timer.id))
         continue;

      cTccTimer t {timer};

      if (t.wakeupHours == na)
         t.wakeupHours = state.wakeupHours;

      for (const auto& v : state.vdrs)
      {
         const cTccVdr& vdr = v.second;

         if (v.first == conflict.vdrUuid || !vdr.target || timer.refusedBy.count(v.first))
            continue;

         cTccFit fit = evalMove(vdr, state.tuners[v.first], t, state.timers[v.first], now);

         if (!fit.fits)
            continue;

         cTccCandidate candidate;

         candidate.fromAny = true;
         candidate.rank = vdrRank(state.order.c_str(), vdr.name.c_str());
         candidate.running = vdr.running;
         candidate.load = fit.load;

         if (!found || proposalBefore(candidate, best))
         {
            found = true;
            best = candidate;
            move.timer = timer;
            move.toUuid = v.first;
            move.toFixed = false;
         }
      }
   }

   return found;
}

//***************************************************************************
// Plan Moves
//***************************************************************************

std::vector<cTccMove> planMoves(cTccState state, time_t now)
{
   std::vector<cTccMove> moves;
   std::map<long,int> usage;     // done id -> number of timers
   std::set<long> copied;        // done ids of timers which have a copy, also the ones moved here

   for (const auto& vdr : state.timers)
      for (const auto& timer : vdr.second)
         if (timer.doneId > 0 && ++usage[timer.doneId] > 1)
            copied.insert(timer.doneId);

   // the VDR of the search timer was changed from 'any' to a fixed one

   for (const auto& vdr : state.timers)
   {
      for (const auto& timer : vdr.second)
      {
         if (timer.wantedVdr.empty() || timer.wantedVdr == "any" || timer.wantedVdr == vdr.first
             || !canMove(timer, copied, now) || timer.refusedBy.count(timer.wantedVdr))
            continue;

         auto target = state.vdrs.find(timer.wantedVdr);
         cTccTimer t {timer};

         if (t.wakeupHours == na)
            t.wakeupHours = state.wakeupHours;

         if (target == state.vdrs.end() || !target->second.target || !canWakeup(target->second, t)
             || !state.tuners[timer.wantedVdr].isKnown(timer.channelId))
            continue;

         cTccMove move;

         move.timer = timer;
         move.toUuid = timer.wantedVdr;
         move.toFixed = true;
         moves.push_back(move);
         copied.insert(timer.doneId);
      }
   }

   for (const auto& move : moves)
      moveTimer(state, move.timer, move.toUuid);

   // solve the conflicts one by one, a move may solve further ones. It ends since each timer is
   //   moved only once

   for (bool moved = true; moved; )
   {
      moved = false;

      for (const auto& conflict : findConflicts(state))
      {
         cTccMove move;

         // a move for this conflict is already in progress

         if (std::any_of(conflict.timers.begin(), conflict.timers.end(),
                         [&](const cTccTimer& t) { return usage[t.doneId] > 1 && t.doneId > 0; }))
            continue;

         if (findMove(state, conflict, copied, now, move))
         {
            moves.push_back(move);
            copied.insert(move.timer.doneId);
            moveTimer(state, move.timer, move.toUuid);
            moved = true;
            break;
         }
      }
   }

   return moves;
}

//***************************************************************************
// Eval Copy
//***************************************************************************

static cTccCopy evalCopy(const cTccTimer& old, const cTccTimer& copy, time_t now)
{
   cTccCopy c;

   c.old = old;
   c.copy = copy;

   // the old timer isn't needed for the first check, due to its margin it may record already

   if (copy.byEpgd && !copy.assumed && !copy.recording && copy.startTime < now + tccCheckInterval)
      c.action = cTccCopy::caWithdraw;
   else if (isRunning(copy, now))
      c.action = cTccCopy::caWait;
   else if (copy.byEpgd && !old.byEpgd)
      c.action = cTccCopy::caWithdraw;
   else if (isRunning(old, now))
      c.action = cTccCopy::caWait;
   else if (copy.byEpgd && old.wantedVdr == old.vdrUuid && copy.vdrUuid != old.vdrUuid && !old.vdrUuid.empty())
      c.action = cTccCopy::caWithdraw;
   else if (copy.assumed && old.assumed)
      c.action = cTccCopy::caDeleteOld;

   return c;
}

//***************************************************************************
// Eval Copies
//***************************************************************************

std::vector<cTccCopy> evalCopies(const cTccState& state, time_t now)
{
   std::vector<cTccCopy> copies;
   std::map<long,std::vector<const cTccTimer*>> byDone;

   for (const auto& vdr : state.timers)
      for (const auto& timer : vdr.second)
         if (timer.doneId > 0)
            byDone[timer.doneId].push_back(&timer);

   for (auto& d : byDone)
   {
      std::vector<const cTccTimer*>& timers = d.second;

      if (timers.size() < 2)
         continue;

      std::sort(timers.begin(), timers.end(), [](const cTccTimer* a, const cTccTimer* b) { return a->id < b->id; });

      // the user has changed or moved one of them, it's the one to keep

      auto user = std::find_if(timers.rbegin(), timers.rend(), [](const cTccTimer* t) { return !t->byEpgd; });

      if (user == timers.rend())
      {
         if (timers[timers.size()-2]->vdrUuid != timers.back()->vdrUuid)
            copies.push_back(evalCopy(*timers[timers.size()-2], *timers.back(), now));

         continue;
      }

      for (const cTccTimer* timer : timers)
      {
         if (timer->byEpgd)
            copies.push_back(timer->id < (*user)->id && timer->assumed ? evalCopy(*timer, **user, now) : evalCopy(**user, *timer, now));
      }
   }

   return copies;
}

//***************************************************************************
// Is Moving
//***************************************************************************

bool isMoving(const cTccState& state, const cTccCopy& c, time_t now)
{
   if (c.action == cTccCopy::caDeleteOld)
      return true;

   if (c.action != cTccCopy::caWait)
      return false;

   // the copy is taken when the VDR runs, epgd wakes it up 'wakeupHours' before the start at the latest

   time_t since = c.copy.inserted;
   auto vdr = state.vdrs.find(c.copy.vdrUuid);
   long hours = c.copy.wakeupHours == na ? state.wakeupHours : c.copy.wakeupHours;

   if (hours > 0 && vdr != state.vdrs.end() && vdr->second.hasMac)
      since = std::max(since, (time_t)(c.copy.startTime - hours * tmeSecondsPerHour));

   return now < since + tccTakeTime;
}

//***************************************************************************
// Remove Moving
//***************************************************************************

std::vector<cTccCopy> removeMoving(cTccState& state, time_t now, bool keepRunning)
{
   std::vector<cTccCopy> moving;

   for (const auto& c : evalCopies(state, now))
      if (isMoving(state, c, now) && !(keepRunning && isRunning(c.old, now)))
         moving.push_back(c);

   for (const auto& c : moving)
   {
      std::vector<cTccTimer>& timers = state.timers[c.old.vdrUuid];

      timers.erase(std::remove_if(timers.begin(), timers.end(),
                                  [&c](const cTccTimer& t) { return t.id == c.old.id; }), timers.end());
   }

   return moving;
}

//***************************************************************************
// Mark Moving
//  - conservative: any conflict which remains at the VDR during the time of
//    the conflict leaves it unsolved
//  - beside that the other timers of the conflict have to fit at its start, a
//    remaining conflict may be found at an earlier time with a timer which
//    ends before
//  - a timer which is already recording isn't removed anymore, it keeps its tuner
//***************************************************************************

static time_t endOf(const cTccConflict& conflict)
{
   time_t end {conflict.timers.empty() ? conflict.startTime : conflict.timers.front().endTime};

   for (const auto& t : conflict.timers)
      end = std::min(end, t.endTime);

   return end;
}

void markMoving(cTccState state, std::vector<cTccConflict>& conflicts, time_t now)
{
   const std::vector<cTccCopy> copies = removeMoving(state, now, true);

   if (copies.empty())
      return;

   const std::vector<cTccConflict> remaining = findConflicts(state);

   for (auto& conflict : conflicts)
   {
      bool remains = std::any_of(remaining.begin(), remaining.end(), [&conflict](const cTccConflict& r)
      {
         return r.vdrUuid == conflict.vdrUuid && r.startTime < endOf(conflict) && conflict.startTime < endOf(r);
      });

      if (remains || !solvesConflict(state.tuners[conflict.vdrUuid], conflict, state.timers[conflict.vdrUuid], na))
         continue;

      for (const auto& c : copies)
      {
         if (c.old.vdrUuid != conflict.vdrUuid || std::none_of(conflict.timers.begin(), conflict.timers.end(),
                                                               [&c](const cTccTimer& t) { return t.id == c.old.id; }))
            continue;

         cTccMoving moving;
         auto vdr = state.vdrs.find(c.copy.vdrUuid);

         moving.timerId = c.old.id;
         moving.vdrUuid = c.copy.vdrUuid;
         moving.vdrName = vdr != state.vdrs.end() ? vdr->second.name : c.copy.vdrName;
         conflict.moving.push_back(moving);
      }
   }
}
