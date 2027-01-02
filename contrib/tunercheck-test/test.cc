/*
 * test.cc - standalone test of cTunerCheck and the fit check (tccfit)
 *
 * See the README file for copyright information
 *
 */

#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <climits>
#include <functional>

#include "lib/tunercheck.h"
#include "lib/tccfit.h"

static int passed {0};
static int failed {0};

typedef std::set<std::string> Ids;

//***************************************************************************
// Models
//***************************************************************************

static void addSat(cTunerCheck& c, int device)
{
   c.addReception("Sa", device, "T1", "H/low");
   c.addReception("Sa2", device, "T4", "H/low");
   c.addReception("Sb", device, "T2", "H/high");
   c.addReception("Sc", device, "T3", "V/low");
}

// devices 1,2 group 1; 3,4 group 2; 5 not bonded (IPTV, two transponders)

static cTunerCheck twoCables(bool keep)
{
   cTunerCheck c;

   c.addDevice(1, 1); c.addDevice(2, 1);
   c.addDevice(3, 2); c.addDevice(4, 2);
   c.addDevice(5, 0);

   for (int d = 1; d <= 4; d++)
      addSat(c, d);

   c.addReception("Ix", 5, "I1", "");
   c.addReception("Iy", 5, "I2", "");
   c.setKeepLiveTuner(keep);

   return c;
}

// devices 1,2 group 1; 3 not bonded (IPTV)

static cTunerCheck oneTuner(bool keep)
{
   cTunerCheck c;

   c.addDevice(1, 0);
   addSat(c, 1);
   c.setKeepLiveTuner(keep);

   return c;
}

static cTunerCheck oneCable(bool keep)
{
   cTunerCheck c;

   c.addDevice(1, 1); c.addDevice(2, 1);
   c.addDevice(3, 0);

   for (int d = 1; d <= 2; d++)
      addSat(c, d);

   c.addReception("Ix", 3, "I1", "");
   c.setKeepLiveTuner(keep);

   return c;
}

//***************************************************************************
// Expect
//***************************************************************************

static const char* resultName(cTunerCheck::Result r)
{
   switch (r)
   {
      case cTunerCheck::trOk:             return "trOk";
      case cTunerCheck::trUnknownChannel: return "trUnknownChannel";
      case cTunerCheck::trConflict:       return "trConflict";
      case cTunerCheck::trNoLiveTuner:    return "trNoLiveTuner";
   }

   return "?";
}

static std::string join(const Ids& ids)
{
   std::string s;

   for (const auto& id : ids)
      s += (s.empty() ? "" : ",") + id;

   return "{" + s + "}";
}

static void expect(const char* name, const cTunerCheck& c, const char* channelId, const Ids& parallel,
                   cTunerCheck::Result result, const Ids& involved)
{
   Ids got;
   cTunerCheck::Result r = c.check(channelId, parallel, got);

   if (r == result && got == involved)
   {
      passed++;
      printf("ok   %s\n", name);
      return;
   }

   failed++;
   printf("FAIL %s: got %s %s, expected %s %s\n", name, resultName(r), join(got).c_str(),
          resultName(result), join(involved).c_str());
}

//***************************************************************************
// Random Live
//  - compares check() with a brute force search over all device assignments
//***************************************************************************

static void randomLive()
{
   int bad {0}, n {200000}, notOk {0};

   srand(1);

   for (int it = 0; it < n; it++)
   {
      int nd = 1 + rand() % 5, nc = 1 + rand() % 6, nt = 1 + rand() % 5;
      bool keep = rand() % 2;
      std::vector<int> grp(nd);

      for (auto& g : grp)
         g = rand() % 3;

      struct R { bool ok; std::string key; };
      std::vector<std::vector<R>> tr(nt, std::vector<R>(nd));

      for (auto& t : tr)
         for (int d = 0; d < nd; d++)
            t[d] = {rand() % 4 != 0, grp[d] ? std::string(1, 'a' + rand() % 3) : ""};

      cTunerCheck c;

      for (int d = 0; d < nd; d++)
         c.addDevice(d + 1, grp[d]);

      c.setKeepLiveTuner(keep);

      std::vector<int> tp(nc);
      Ids known, set;

      for (int k = 0; k < nc; k++)
      {
         tp[k] = rand() % nt;

         for (int d = 0; d < nd; d++)
            if (tr[tp[k]][d].ok)
               c.addReception(("c" + std::to_string(k)).c_str(), d + 1, ("t" + std::to_string(tp[k])).c_str(), tr[tp[k]][d].key.c_str());
      }

      // random set of the known channels (at least one)

      for (int k = 0; k < nc; k++)
      {
         std::string id = "c" + std::to_string(k);

         if (!c.isKnown(id))
            continue;

         known.insert(id);

         if (set.empty() || rand() % 3)
         {
            set.insert(id);
         }
      }

      if (set.empty())
         continue;

      // brute force: feasible assignment of 'ids', and one which leaves free
      //   units (whole bond groups, unbonded devices) receiving every known channel

      auto bruteForce = [&](const Ids& ids, bool& feasible, bool& live)
      {
         std::set<int> u;

         for (const auto& id : ids)
            u.insert(tp[atoi(id.c_str() + 1)]);

         std::vector<int> l(u.begin(), u.end());
         std::vector<int> a;

         feasible = live = false;

         std::function<void(size_t)> f = [&](size_t i)
         {
            if (i == l.size())
            {
               feasible = true;
               std::set<int> busy(a.begin(), a.end());
               bool covers {true};

               for (const auto& id : known)
               {
                  int t = tp[atoi(id.c_str() + 1)];
                  bool any {false};

                  for (int d = 0; d < nd && !any; d++)
                  {
                     if (!tr[t][d].ok)
                        continue;

                     bool free {true};

                     for (int b : busy)
                        if (b == d || (grp[d] && grp[b] == grp[d]))
                           free = false;

                     any = free;
                  }

                  covers = covers && any;
               }

               live = live || covers;
               return;
            }

            for (int d = 0; d < nd; d++)
            {
               if (!tr[l[i]][d].ok)
                  continue;

               bool ok {true};

               for (size_t j = 0; j < i; j++)
                  if (a[j] == d || (grp[d] && grp[a[j]] == grp[d] && tr[l[j]][a[j]].key != tr[l[i]][d].key))
                     ok = false;

               if (!ok)
                  continue;

               a.push_back(d);
               f(i + 1);
               a.pop_back();
            }
         };

         f(0);
      };

      bool feasible, live;

      bruteForce(set, feasible, live);

      // channels whose removal leaves a free tuner for live TV

      Ids freeing;

      for (const auto& id : set)
      {
         Ids others {set};
         bool fe, li;

         others.erase(id);
         bruteForce(others, fe, li);

         if (li)
            freeing.insert(id);
      }

      // every channel of a feasible set gets the same answer, an infeasible set
      //   leads to at least one channel with a device conflict and never to trNoLiveTuner

      bool expectOk = feasible && (!keep || live);
      bool anyNotOk {false};

      for (const auto& id : set)
      {
         Ids parallel {set};
         Ids involved;

         parallel.erase(id);
         cTunerCheck::Result r = c.check(id, parallel, involved);

         if (r != cTunerCheck::trOk)
         {
            anyNotOk = true;

            if (!involved.count(id))
               bad++;
         }

         if (feasible && (r == cTunerCheck::trOk) != expectOk)
            bad++;

         if (!feasible && r == cTunerCheck::trNoLiveTuner)
            bad++;

         // involved of trNoLiveTuner: 'id' plus the freeing channels, all if there is none

         if (r == cTunerCheck::trNoLiveTuner)
         {
            Ids expected {freeing};

            if (expected.empty())
               expected = set;

            expected.insert(id);

            if (involved != expected)
               bad++;
         }

         // getConflict() returns the involved channels of a conflict

         if (c.getConflict(id, parallel) != (r >= cTunerCheck::trConflict ? involved : Ids{}))
            bad++;
      }

      if (anyNotOk == expectOk)
         bad++;

      notOk += anyNotOk;
   }

   printf("%s randomLive: %d cases, %d not ok, %d wrong\n", bad ? "FAIL" : "ok  ", n, notOk, bad);

   if (bad)
      failed++;
   else
      passed++;
}

//***************************************************************************
// Fit Check
//  - evalFit() and solvesConflict() with the models above, times on one day
//***************************************************************************

static time_t at(int hhmm)
{
   return 1766300000 + hhmm / 100 * 3600 + hhmm % 100 * 60;
}

static cTccTimer tccTimer(long id, const char* channelId, int begin, int end)
{
   cTccTimer t;

   t.id = id;
   t.vdrUuid = "v1";
   t.channelId = channelId;
   t.begin = begin;
   t.end = end;
   t.startTime = at(begin);
   t.endTime = at(end);

   return t;
}

static cTccVdr tccVdr(bool running, bool hasMac)
{
   cTccVdr v;

   v.uuid = "v2";
   v.name = "target";
   v.running = running;
   v.hasMac = hasMac;

   return v;
}

static std::string fitText(const cTccFit& f)
{
   std::string s = std::string(f.fits ? "fits" : "no") + " reason '" + f.reason + "'"
      + (f.wakeup ? " wakeup" : "") + " conflicting {";

   for (size_t i = 0; i < f.conflicting.size(); i++)
      s += (i ? "," : "") + std::to_string(f.conflicting[i].id);

   return s + "}";
}

static void report(const char* name, bool ok, const std::string& got)
{
   if (ok)
   {
      passed++;
      printf("ok   %s\n", name);
      return;
   }

   failed++;
   printf("FAIL %s: %s\n", name, got.c_str());
}

static void fitNoDevices()
{
   cTunerCheck c;
   cTccFit f = evalFit(tccVdr(true, true), c, tccTimer(1, "Sa", 2000, 2100), {}, 0);

   report("fitNoDevices", !f.fits && f.reason == "devices", fitText(f));
}

static void fitUnknownChannel()
{
   cTunerCheck c = oneCable(false);
   cTccFit f = evalFit(tccVdr(true, true), c, tccTimer(1, "Zz", 2000, 2100), {}, 0);

   report("fitUnknownChannel", !f.fits && f.reason == "channel", fitText(f));
}

static void fitNoWakeup()
{
   cTunerCheck c = oneCable(false);
   cTccTimer never = tccTimer(1, "Sa", 2000, 2100);
   cTccTimer byDefault = tccTimer(1, "Sa", 2000, 2100);

   never.wakeupHours = 0;

   cTccFit f1 = evalFit(tccVdr(false, true), c, never, {}, 0);
   cTccFit f2 = evalFit(tccVdr(false, false), c, byDefault, {}, 0);
   cTccFit f3 = evalFit(tccVdr(false, true), c, byDefault, {}, 0);

   report("fitNoWakeup",
          !f1.fits && f1.reason == "wakeup" && f1.wakeup &&
          !f2.fits && f2.reason == "wakeup" && f2.wakeup &&
          f3.fits && f3.reason == "" && f3.wakeup,
          fitText(f1) + " / " + fitText(f2) + " / " + fitText(f3));
}

static void fitConflict()
{
   cTunerCheck c = oneCable(false);
   cTccFit f = evalFit(tccVdr(true, true), c, tccTimer(1, "Sb", 2000, 2100), {tccTimer(2, "Sa", 2030, 2200)}, 0);

   report("fitConflict", !f.fits && f.reason == "conflict" && !f.wakeup &&
          f.conflicting.size() == 1 && f.conflicting[0].id == 2, fitText(f));
}

static void fitIgnoresItself()
{
   cTunerCheck c = oneCable(false);
   cTccFit f = evalFit(tccVdr(true, true), c, tccTimer(1, "Sb", 2000, 2100), {tccTimer(2, "Sa", 2030, 2200)}, 2);

   report("fitIgnoresItself", f.fits && f.reason == "" && f.conflicting.empty(), fitText(f));
}

static void noSingleMove()
{
   cTunerCheck c = oneCable(false);
   cTccConflict conflict;

   conflict.vdrUuid = "v1";
   conflict.startTime = at(2000);
   conflict.timers = { tccTimer(1, "Sa", 2000, 2100), tccTimer(2, "Sb", 2000, 2100), tccTimer(3, "Sc", 2000, 2100) };

   std::string got;
   bool ok {true};

   for (const auto& t : conflict.timers)
   {
      bool solves = solvesConflict(c, conflict, conflict.timers, t.id);

      got += "without " + std::to_string(t.id) + (solves ? " solves " : " doesn't solve ");
      ok = ok && !solves;
   }

   report("noSingleMove", ok, got);
}

static void solvesTwo()
{
   cTunerCheck c = oneCable(false);
   cTccConflict conflict;

   conflict.vdrUuid = "v1";
   conflict.startTime = at(2000);
   conflict.timers = { tccTimer(1, "Sa", 2000, 2100), tccTimer(2, "Sb", 2000, 2100) };

   bool all = solvesConflict(c, conflict, conflict.timers, 0);
   bool withoutSa = solvesConflict(c, conflict, conflict.timers, 1);
   bool withoutSb = solvesConflict(c, conflict, conflict.timers, 2);

   report("solvesTwo", !all && withoutSa && withoutSb,
          std::string("nothing removed ") + (all ? "solves" : "doesn't solve")
          + ", without Sa " + (withoutSa ? "solves" : "doesn't solve")
          + ", without Sb " + (withoutSb ? "solves" : "doesn't solve"));
}

static void solvesLive()
{
   cTunerCheck c = oneCable(true);
   cTccConflict conflict;

   conflict.vdrUuid = "v1";
   conflict.startTime = at(2000);
   conflict.kind = cTccConflict::ckLiveTuner;
   conflict.timers = { tccTimer(1, "Sa", 2000, 2100) };

   bool all = solvesConflict(c, conflict, conflict.timers, 0);
   bool withoutSa = solvesConflict(c, conflict, conflict.timers, 1);

   report("solvesLive", !all && withoutSa,
          std::string("nothing removed ") + (all ? "solves" : "doesn't solve")
          + ", without Sa " + (withoutSa ? "solves" : "doesn't solve"));
}

static void fitLiveTuner()
{
   cTunerCheck c = oneCable(true);
   cTccFit f = evalFit(tccVdr(true, true), c, tccTimer(1, "Sa", 2000, 2100), {}, 0);

   report("fitLiveTuner", !f.fits && f.reason == "livetuner" && f.conflicting.empty(), fitText(f));
}

// the existing timer started before and still runs at the start of the new one

static void fitRunningBefore()
{
   cTunerCheck c = oneCable(false);
   cTccFit f = evalFit(tccVdr(true, true), c, tccTimer(1, "Sb", 2000, 2100), {tccTimer(2, "Sa", 1900, 2030)}, 0);

   report("fitRunningBefore", !f.fits && f.reason == "conflict" &&
          f.conflicting.size() == 1 && f.conflicting[0].id == 2, fitText(f));
}

// [start, end) - a timer ending at the start or starting at the end doesn't count

static void countOverlap()
{
   cTccTimer timer = tccTimer(1, "Sa", 2000, 2100);
   int n = countOverlapping(timer, { tccTimer(1, "Sa", 2000, 2100),     // itself
                                     tccTimer(2, "Sb", 1900, 2000),     // ends at the start
                                     tccTimer(3, "Sb", 2100, 2200),     // starts at the end
                                     tccTimer(4, "Sb", 1930, 2001),
                                     tccTimer(5, "Sb", 2059, 2300) });

   report("countOverlap", n == 2, "got " + std::to_string(n) + ", expected 2");
}

static void proposalOrder()
{
   auto candidate = [](int option, bool fromAny, bool running, int load)
   {
      cTccCandidate c;

      c.option = option;
      c.fromAny = fromAny;
      c.running = running;
      c.load = load;

      return c;
   };

   // each level decides before the next one

   bool anyFirst = proposalBefore(candidate(0, true, false, 5), candidate(1, false, true, 0))
      && !proposalBefore(candidate(1, false, true, 0), candidate(0, true, false, 5));
   bool runningFirst = proposalBefore(candidate(0, false, true, 5), candidate(1, false, false, 0))
      && !proposalBefore(candidate(1, false, false, 0), candidate(0, false, true, 5));
   bool loadFirst = proposalBefore(candidate(0, false, true, 1), candidate(1, false, true, 2))
      && !proposalBefore(candidate(1, false, true, 2), candidate(0, false, true, 1));
   bool equal = !proposalBefore(candidate(0, true, true, 1), candidate(1, true, true, 1));

   // sorted as in getTimerConflicts(), equal candidates keep their order

   std::vector<cTccCandidate> list { candidate(0, false, false, 0), candidate(1, false, true, 3),
                                     candidate(2, false, true, 1), candidate(3, true, false, 9),
                                     candidate(4, false, true, 1) };

   std::stable_sort(list.begin(), list.end(), proposalBefore);

   std::string order;

   for (const auto& c : list)
      order += std::to_string(c.option);

   report("proposalOrder", anyFirst && runningFirst && loadFirst && equal && order == "32410",
          std::string("any ") + (anyFirst ? "ok" : "wrong") + ", running " + (runningFirst ? "ok" : "wrong")
          + ", load " + (loadFirst ? "ok" : "wrong") + ", equal " + (equal ? "ok" : "wrong")
          + ", order " + order + " (expected 32410)");
}

// the fixed order of the target VDRs (parameter 'timerVdrOrder') beats running and load

static void proposalRank()
{
   auto candidate = [](int option, int rank, bool running, int load)
   {
      cTccCandidate c;

      c.option = option;
      c.rank = rank;
      c.running = running;
      c.load = load;

      return c;
   };

   bool rankFirst = proposalBefore(candidate(0, 0, false, 5), candidate(1, 1, true, 0))
      && !proposalBefore(candidate(1, 1, true, 0), candidate(0, 0, false, 5));
   bool unlistedLast = proposalBefore(candidate(0, 2, false, 5), candidate(1, INT_MAX, true, 0));
   bool equalRunning = proposalBefore(candidate(0, 1, true, 5), candidate(1, 1, false, 0));
   bool equalLoad = proposalBefore(candidate(0, 1, true, 1), candidate(1, 1, true, 2))
      && !proposalBefore(candidate(1, 1, true, 2), candidate(0, 1, true, 1));

   // any first stays: it decides which timer is moved

   cTccCandidate any = candidate(0, INT_MAX, false, 9);
   any.fromAny = true;
   bool anyFirst = proposalBefore(any, candidate(1, 0, true, 0));

   // empty order -> all ranks equal -> the order without ranks (see proposalOrder)

   std::vector<cTccCandidate> list { candidate(0, vdrRank("", "a"), false, 0), candidate(1, vdrRank("", "b"), true, 3),
                                     candidate(2, vdrRank("", "c"), true, 1) };

   std::stable_sort(list.begin(), list.end(), proposalBefore);

   std::string order;

   for (const auto& c : list)
      order += std::to_string(c.option);

   report("proposalRank", rankFirst && unlistedLast && equalRunning && equalLoad && anyFirst && order == "210",
          std::string("rank ") + (rankFirst ? "ok" : "wrong") + ", unlisted " + (unlistedLast ? "ok" : "wrong")
          + ", running " + (equalRunning ? "ok" : "wrong") + ", load " + (equalLoad ? "ok" : "wrong")
          + ", any " + (anyFirst ? "ok" : "wrong") + ", order " + order + " (expected 210)");
}

// position of a VDR in the order: trimmed, case-insensitive, unknown and empty -> INT_MAX

static void rankOfVdr()
{
   struct { const char* order; const char* name; int expected; } cases[] =
   {
      { "vdr1,vdr2,vdr3",       "vdr1",  0 },
      { "vdr1,vdr2,vdr3",       "vdr3",  2 },
      { " vdr1 , VDR2 ,vdr3 ",  "vdr2",  1 },
      { "vdr1,vdr2",            " Vdr1 ", 0 },
      { "vdr1,vdr2",            "vdr",   INT_MAX },
      { "vdr1,vdr2",            "vdr22", INT_MAX },
      { "vdr1,,vdr2",           "vdr2",  2 },
      { "vdr1,vdr2",            "",      INT_MAX },
      { "",                     "vdr1",  INT_MAX },
      { nullptr,                "vdr1",  INT_MAX },
      { "vdr1",                 nullptr, INT_MAX }
   };

   std::string got;
   bool ok {true};

   for (const auto& c : cases)
   {
      int rank = vdrRank(c.order, c.name);

      if (rank != c.expected)
      {
         ok = false;
         got += std::string("'") + (c.order ? c.order : "(null)") + "' / '" + (c.name ? c.name : "(null)")
            + "' -> " + std::to_string(rank) + " expected " + std::to_string(c.expected) + "; ";
      }
   }

   report("rankOfVdr", ok, got);
}

// a running timer (recording or start passed) is never a move option

static void moveRunning()
{
   cTunerCheck c = oneCable(false);
   cTccTimer recording = tccTimer(1, "Sa", 2000, 2100);
   cTccTimer started = tccTimer(1, "Sa", 2000, 2100);
   cTccTimer later = tccTimer(1, "Sa", 2000, 2100);

   recording.recording = true;

   cTccFit f1 = evalMove(tccVdr(true, true), c, recording, {}, at(1900));
   cTccFit f2 = evalMove(tccVdr(true, true), c, started, {}, at(2000));
   cTccFit f3 = evalMove(tccVdr(true, true), c, later, {}, at(1959));

   report("moveRunning",
          !f1.fits && f1.reason == "running" && f1.vdrUuid == "v2" &&
          !f2.fits && f2.reason == "running" &&
          f3.fits && f3.reason == "",
          fitText(f1) + " / " + fitText(f2) + " / " + fitText(f3));
}

// the load of the target: overlapping timers without the timer itself and 'ignoreId'

static void fitLoad()
{
   cTunerCheck c = twoCables(false);
   cTccFit f = evalFit(tccVdr(true, true), c, tccTimer(1, "Sa", 2000, 2100),
                       { tccTimer(1, "Sa", 2000, 2100),      // itself
                         tccTimer(2, "Sb", 1900, 2000),      // ends at the start
                         tccTimer(3, "Sb", 1930, 2030),
                         tccTimer(4, "Sb", 2059, 2300),
                         tccTimer(5, "Sb", 2015, 2045) }, 5);

   report("fitLoad", f.fits && f.load == 2, fitText(f) + " load " + std::to_string(f.load) + ", expected 2");
}

//***************************************************************************
// Timer Distribution
//  - VDRs 'A', 'B' and 'C' with one tuner each, channels as in the models above
//***************************************************************************

static cTccState distState(const char* order = "A,B,C")
{
   cTccState state;

   for (const char* name : {"A", "B", "C"})
   {
      cTccVdr v;

      v.uuid = std::string("uuid") + name;
      v.name = name;
      v.running = true;
      v.hasMac = true;
      v.target = true;

      state.vdrs[v.uuid] = v;
      state.tuners[v.uuid] = oneTuner(false);
   }

   state.order = order;
   state.wakeupHours = 48;

   return state;
}

static void book(cTccState& state, const char* vdrUuid, long id, const char* channelId, int begin, int end)
{
   addTimer(state, vdrUuid, tccTimer(id, channelId, begin, end));
}

static void expectVdr(const char* name, cTccState state, const char* expected, const char* channelId = "Sa")
{
   std::string got = chooseVdr(state, tccTimer(na, channelId, 2000, 2100));

   report(name, got == expected, "got '" + got + "', expected '" + expected + "'");
}

static void chooseTests()
{
   expectVdr("chooseFirstFree", distState(), "uuidA");

   cTccState s = distState();
   book(s, "uuidA", 1, "Sb", 2030, 2200);
   expectVdr("chooseSkipsConflict", s, "uuidB");

   s = distState();
   s.tuners["uuidA"] = cTunerCheck();
   s.tuners["uuidA"].addDevice(1, 0);
   s.tuners["uuidA"].addReception("Sb", 1, "T2", "");
   expectVdr("chooseSkipsUnknownChannel", s, "uuidB");

   s = distState();
   book(s, "uuidA", 1, "Sb", 2000, 2100);
   book(s, "uuidC", 2, "Sb", 2000, 2100);
   s.tuners["uuidB"].setKeepLiveTuner(true);
   expectVdr("chooseLiveTunerBeforeConflict", s, "uuidB");

   // only the live tuner is missing at the start, but there is a real conflict later

   book(s, "uuidB", 3, "Sb", 2030, 2200);
   expectVdr("chooseLiveTunerWithLaterConflict", s, "uuidA");

   s = distState();
   book(s, "uuidA", 1, "Sb", 2000, 2100);
   book(s, "uuidB", 2, "Sb", 2000, 2100);
   book(s, "uuidC", 3, "Sb", 2000, 2100);
   expectVdr("chooseConflictByOrder", s, "uuidA");

   s = distState();
   s.vdrs["uuidA"].running = s.vdrs["uuidA"].hasMac = false;
   book(s, "uuidA", 1, "Sb", 2000, 2100);
   book(s, "uuidB", 2, "Sb", 2000, 2100);
   s.tuners["uuidC"] = cTunerCheck();
   expectVdr("chooseNeverUnwakeable", s, "uuidB");

   s.vdrs["uuidA"].hasMac = true;
   s.wakeupHours = 0;
   expectVdr("chooseNeverWithoutWakeup", s, "uuidB");

   expectVdr("chooseNoReception", distState(), "any", "Zz");

   s = distState();
   s.tuners.clear();
   expectVdr("chooseNoDevices", s, "any");

   s = distState("");
   s.vdrs["uuidA"].running = false;
   book(s, "uuidB", 1, "Sa", 2000, 2100);
   expectVdr("chooseWithoutOrder", s, "uuidC");

   s = distState();
   s.vdrs["uuidA"].target = false;
   expectVdr("chooseNotShared", s, "uuidB");

   s = distState();
   book(s, "uuidA", 1, "Sb", 2300, 2330);
   book(s, "uuidA", 2, "Sb", 2000, 2100);
   expectVdr("chooseSeesAdded", s, "uuidB");
   report("addKeepsOrder", s.timers["uuidA"][0].id == 2 && s.timers["uuidA"][0].vdrUuid == "uuidA" &&
          s.timers["uuidA"][0].vdrName == "A", "wrong order or VDR");
}

static std::string conflictText(const std::vector<cTccConflict>& conflicts)
{
   std::string s;

   for (const auto& c : conflicts)
   {
      s += "[" + c.vdrName + ":";

      for (const auto& t : c.timers)
         s += " " + std::to_string(t.id);

      s += "]";
   }

   return s;
}

static void expectConflicts(const char* name, cTccState state, const char* expected)
{
   std::string got = conflictText(findConflicts(state));

   report(name, got == expected, "got '" + got + "', expected '" + expected + "'");
}

static void findTests()
{
   cTccState s = distState();
   book(s, "uuidA", 1, "Sa", 2000, 2100);
   book(s, "uuidA", 2, "Sb", 2030, 2200);
   expectConflicts("findTwo", s, "[A: 1 2]");

   s = distState();
   book(s, "uuidA", 1, "Sa", 2000, 2100);
   book(s, "uuidA", 2, "Sb", 2000, 2100);
   expectConflicts("findSameStartOnce", s, "[A: 1 2]");

   s.tuners["uuidA"] = cTunerCheck();
   expectConflicts("findSkipsNoDevices", s, "");

   s = distState();
   book(s, "uuidA", 1, "Zz", 2000, 2100);
   book(s, "uuidA", 2, "Sb", 2030, 2200);
   expectConflicts("findIgnoresUnknownChannel", s, "");

   s = distState();
   book(s, "uuidA", 1, "Sa", 2000, 2100);
   book(s, "uuidA", 2, "Sb", 2100, 2200);
   expectConflicts("findNotBackToBack", s, "");
}

// a timer created by epgd for a search timer with VDR 'any', taken by its VDR

static cTccTimer autoTimer(long id, const char* channelId, int begin, int end)
{
   cTccTimer t = tccTimer(id, channelId, begin, end);

   t.doneId = 1000 + id;
   t.wantedVdr = "any";
   t.fromAny = t.byEpgd = t.assumed = true;

   return t;
}

static std::string moveText(const std::vector<cTccMove>& moves)
{
   std::string s;

   for (const auto& m : moves)
      s += std::to_string(m.timer.id) + "->" + m.toUuid + (m.toFixed ? "(fixed) " : " ");

   return s;
}

static void expectMoves(const char* name, const cTccState& state, const char* expected, time_t now = 0)
{
   std::string got = moveText(planMoves(state, now ? now : at(1200)));

   report(name, got == expected, "got '" + got + "', expected '" + expected + "'");
}

// conflict of timer 1 ('any') and timer 2 (fixed) at VDR A

static cTccState conflictState(const cTccTimer& timer)
{
   cTccState s = distState();
   cTccTimer fixed = autoTimer(2, "Sb", 2000, 2100);

   fixed.wantedVdr = "uuidA";
   fixed.fromAny = false;

   addTimer(s, "uuidA", timer);
   addTimer(s, "uuidA", fixed);

   return s;
}

static void moveTests()
{
   const cTccTimer timer = autoTimer(1, "Sa", 2000, 2100);
   cTccTimer t = timer;

   expectMoves("moveAuto", conflictState(t), "1->uuidB ");

   t.wantedVdr = "uuidA"; t.fromAny = false;
   expectMoves("moveNeverFixed", conflictState(t), "");

   t.wantedVdr = "";
   expectMoves("moveNotManual", conflictState(t), "");

   t = timer; t.byEpgd = false;
   expectMoves("moveNotByUser", conflictState(t), "");

   t = timer; t.assumed = false;
   expectMoves("moveNotPending", conflictState(t), "");

   t = timer; t.doneId = 0;
   expectMoves("moveNotWithoutDone", conflictState(t), "");

   t = timer; t.recording = true;
   expectMoves("moveNotRunning", conflictState(t), "");

   expectMoves("moveLeadTooShort", conflictState(timer), "", at(2000) - tccCheckInterval + 1);
   expectMoves("moveLead", conflictState(timer), "1->uuidB ", at(2000) - tccCheckInterval);

   t = timer; t.refusedBy = {"uuidB"};
   expectMoves("moveNotRefused", conflictState(t), "1->uuidC ");

   t.refusedBy.insert("uuidC");
   expectMoves("moveRefusedByAll", conflictState(t), "");

   // the timer has a copy at B not taken yet

   cTccState s = conflictState(timer);
   t = timer; t.id = 5; t.assumed = false;
   addTimer(s, "uuidB", t);
   expectMoves("moveNotTwice", s, "");

   // ... which was taken meanwhile, the old one will be deleted first

   s.timers["uuidB"][0].assumed = true;
   expectMoves("moveNotTwiceTaken", s, "");

   // timer 1 collides with 2 at 20:00 and with 3 at 20:30

   s = conflictState(autoTimer(1, "Sa", 2000, 2200));
   t = autoTimer(3, "Sb", 2100, 2200); t.fromAny = false; t.wantedVdr = "uuidA";
   addTimer(s, "uuidA", t);
   expectMoves("moveSolvesTwo", s, "1->uuidB ");

   // two conflicts at A at the same time as B takes only one of them

   s = distState();
   addTimer(s, "uuidA", autoTimer(1, "Sa", 2000, 2100));
   addTimer(s, "uuidA", autoTimer(2, "Sb", 2030, 2200));
   addTimer(s, "uuidA", autoTimer(3, "Sc", 2130, 2300));
   book(s, "uuidB", 4, "Sb", 2130, 2200);
   {
      std::vector<cTccMove> moves = planMoves(s, at(1200));

      for (const auto& m : moves)
      {
         auto& from = s.timers[m.timer.vdrUuid];

         from.erase(std::remove_if(from.begin(), from.end(), [&](const cTccTimer& x) { return x.id == m.timer.id; }), from.end());
         addTimer(s, m.toUuid, m.timer);
      }

      report("moveChain", moves.size() == 1 || moves.size() == 2, moveText(moves));
      report("moveChainSolved", findConflicts(s).empty(), moveText(moves) + conflictText(findConflicts(s)));
      expectMoves("moveStable", s, "");
   }

   // three timers with one tuner, removing one isn't enough

   s = distState();
   for (const char* c : {"Sa", "Sb", "Sc"})
   {
      cTccTimer f = autoTimer(c[1], c, 2000, 2100);

      f.wantedVdr = *(c+1) == 'a' ? "any" : "uuidA";
      f.fromAny = *(c+1) == 'a';
      addTimer(s, "uuidA", f);
   }
   expectMoves("moveNoSingleSolution", s, "");

   // search timer changed from 'any' to a fixed VDR

   t = autoTimer(1, "Sa", 2000, 2100); t.wantedVdr = "uuidA"; t.fromAny = false;
   s = distState();
   addTimer(s, "uuidB", t);
   expectMoves("moveToFixed", s, "1->uuidA(fixed) ");

   book(s, "uuidA", 2, "Sb", 2000, 2100);
   expectMoves("moveToFixedWithConflict", s, "1->uuidA(fixed) ");

   s = distState();
   s.tuners["uuidA"] = cTunerCheck();
   addTimer(s, "uuidB", t);
   expectMoves("moveToFixedNoDevices", s, "");

   s = distState();
   t.channelId = "Zz";
   addTimer(s, "uuidB", t);
   expectMoves("moveToFixedNoReception", s, "");

   s = distState();
   s.vdrs["uuidA"].running = s.vdrs["uuidA"].hasMac = false;
   t.channelId = "Sa";
   addTimer(s, "uuidB", t);
   expectMoves("moveToFixedNotWakeable", s, "");

   s = distState();
   t.wantedVdr = "gone";
   addTimer(s, "uuidB", t);
   expectMoves("moveToUnknownVdr", s, "");
}

// timer 1 at A and its copy 7 at B

static void expectCopy(const char* name, const cTccTimer& old, const cTccTimer& copy, const char* expected, time_t now = 0)
{
   cTccState s = distState();
   std::string got;

   addTimer(s, "uuidA", old);
   addTimer(s, "uuidB", copy);

   for (const auto& c : evalCopies(s, now ? now : at(1200)))
      got += std::to_string(c.old.id) + "/" + std::to_string(c.copy.id) +
         (c.action == cTccCopy::caWait ? " wait " : c.action == cTccCopy::caDeleteOld ? " delete " : " withdraw ");

   report(name, got == expected, "got '" + got + "', expected '" + expected + "'");
}

static void copyTests()
{
   const cTccTimer old = autoTimer(1, "Sa", 2000, 2100);
   cTccTimer copy = old;

   copy.id = 7;

   cTccTimer pending = copy;

   pending.assumed = false;

   expectCopy("copyWaits", old, pending, "1/7 wait ");
   expectCopy("copyTaken", old, copy, "1/7 delete ");
   expectCopy("copyLate", old, pending, "1/7 withdraw ", at(1946));

   cTccTimer changed = old;

   changed.byEpgd = false;
   expectCopy("copyOldChanged", changed, pending, "1/7 withdraw ");
   expectCopy("copyOldChangedTaken", changed, copy, "1/7 withdraw ");

   cTccTimer running = old;

   running.recording = true;
   expectCopy("copyOldRunning", running, copy, "1/7 wait ");
   expectCopy("copyStarted", old, copy, "1/7 wait ", at(2001));

   // an open request for the old one (e.g. adjust to a moved broadcast)

   cTccTimer adjust = old;

   adjust.assumed = false;
   expectCopy("copyOldPending", adjust, copy, "1/7 wait ");

   cTccTimer a = old, b = pending;

   a.doneId = b.doneId = 0;
   expectCopy("copyWithoutDone", a, b, "");

   a = old; b = copy;
   a.byEpgd = b.byEpgd = false;
   expectCopy("copyByUser", a, b, "");

   b = pending; b.byEpgd = false;
   expectCopy("copyChangedByUser", old, b, "1/7 wait ");
   b.assumed = true;
   expectCopy("copyChangedByUserTaken", old, b, "1/7 delete ");

   // not taken by the target, the old one is already recording (starts earlier due to its margin)

   expectCopy("copyLateOldRunning", running, pending, "1/7 withdraw ", at(1955));

   // the search timer got the VDR of the old timer as fixed one

   a = old; a.wantedVdr = a.vdrUuid = "uuidA";
   b = copy; b.wantedVdr = "uuidA"; b.vdrUuid = "uuidB";
   expectCopy("copyFixedAtOld", a, b, "1/7 withdraw ");
   b.assumed = false;
   expectCopy("copyFixedAtOldPending", a, b, "1/7 withdraw ");
   a.wantedVdr = b.wantedVdr = "uuidB"; b.assumed = true;
   expectCopy("copyFixedAtTarget", a, b, "1/7 delete ");
}

// is the conflict of timer 1 (at A) held back while its copy 7 waits at B, start 20:00

static void expectMoving(const char* name, const cTccState& state, bool expected, time_t now)
{
   std::vector<cTccCopy> copies = evalCopies(state, now);

   report(name, copies.size() == 1 && isMoving(state, copies[0], now) == expected, expected ? "expected moving" : "expected not moving");
}

static void movingTests()
{
   cTccTimer old = autoTimer(1, "Sa", 2000, 2100);
   cTccTimer copy = old;

   copy.id = 7;
   copy.assumed = false;
   copy.inserted = at(1200);

   cTccState s = distState();

   addTimer(s, "uuidA", old);
   addTimer(s, "uuidB", copy);

   s.wakeupHours = 2;
   s.vdrs["uuidB"].hasMac = true;

   cTccTimer& c = s.timers["uuidB"][0];

   // B is woken up at 18:00, then it has half an hour to take the copy. It doesn't matter if it runs
   //   already, just started (needs some minutes to take the timers) or is off

   for (bool running : {true, false})
   {
      s.vdrs["uuidB"].running = running;
      expectMoving(running ? "movingFresh" : "movingFreshOff", s, true, at(1214));
      expectMoving(running ? "movingBeforeWakeup" : "movingBeforeWakeupOff", s, true, at(1759));
      expectMoving(running ? "movingWokenUp" : "movingWokenUpOff", s, true, at(1829));
      expectMoving(running ? "movingNotTaken" : "movingNotTakenOff", s, false, at(1830));
   }

   c.wakeupHours = 4;
   expectMoving("movingOwnWakeupHours", s, false, at(1630));

   // moved after the time of the wakeup

   c.wakeupHours = 12;
   expectMoving("movingLate", s, true, at(1229));
   expectMoving("movingLateNotTaken", s, false, at(1230));

   // epgd doesn't wake it up

   c.wakeupHours = 0;
   expectMoving("movingNeverWokenUp", s, false, at(1230));
   c.wakeupHours = na;
   s.vdrs["uuidB"].hasMac = false;
   expectMoving("movingNotWakeable", s, false, at(1230));
   s.vdrs["uuidB"].hasMac = true;

   // not taken in time, the old one stays

   c.wakeupHours = 1;
   expectMoving("movingWithdrawn", s, false, at(1946));
   c.wakeupHours = na;

   // taken by B, but the old one has an open request (its VDR is off)

   c.assumed = true;
   expectMoving("movingTaken", s, true, at(1900));
   s.timers["uuidA"][0].assumed = false;
   expectMoving("movingOldPending", s, true, at(1759));
   expectMoving("movingOldNotDeleted", s, false, at(1830));
}

// is a conflict marked as solved by the pending moves, text like '1>uuidB '

static std::string movingText(cTccState state, time_t now)
{
   std::vector<cTccConflict> conflicts = findConflicts(state);
   std::string text;

   markMoving(state, conflicts, now);

   for (const auto& c : conflicts)
   {
      text += "[";

      for (const auto& m : c.moving)
         text += std::to_string(m.timerId) + ">" + m.vdrUuid + " ";

      text += "]";
   }

   return text;
}

static void expectMarked(const char* name, const cTccState& state, const char* expected, time_t now)
{
   std::string got = movingText(state, now);

   report(name, got == expected, std::string("got ") + got + ", expected " + expected);
}

static void markMovingTests()
{
   // timer 1 (at A) is moved to B, timer 2 stays at A

   cTccTimer old = autoTimer(1, "Sa", 2000, 2100);
   cTccTimer copy = old;
   cTccTimer other = autoTimer(2, "Sb", 2030, 2130);

   copy.id = 7;
   copy.assumed = false;
   copy.inserted = at(1200);

   cTccState s = distState();

   s.wakeupHours = 2;
   s.vdrs["uuidB"].hasMac = true;

   addTimer(s, "uuidA", old);
   addTimer(s, "uuidA", other);
   expectMarked("markWithoutMove", s, "[]", at(1214));

   addTimer(s, "uuidB", copy);
   expectMarked("markMoving", s, "[1>uuidB ]", at(1214));
   expectMarked("markNotTaken", s, "[]", at(1830));

   // another conflict at A remains, at the same time and later

   cTccState t = s;

   addTimer(t, "uuidA", autoTimer(3, "Sc", 2030, 2130));
   expectMarked("markRemains", t, "[]", at(1214));

   t = s;
   addTimer(t, "uuidA", autoTimer(3, "Sa", 2200, 2300));
   addTimer(t, "uuidA", autoTimer(4, "Sb", 2200, 2300));
   expectMarked("markOtherConflict", t, "[1>uuidB ][]", at(1214));

   // the copy itself leads to a conflict at B, this one isn't solved

   t = s;
   addTimer(t, "uuidB", autoTimer(3, "Sb", 2030, 2130));
   expectMarked("markConflictAtTarget", t, "[1>uuidB ][]", at(1214));

   // 2 and 3 still collide, but this conflict is found earlier and with timer 4 which ends before

   t = distState();
   addTimer(t, "uuidA", old);
   addTimer(t, "uuidB", copy);
   addTimer(t, "uuidA", autoTimer(2, "Sb", 1910, 2130));
   addTimer(t, "uuidA", autoTimer(3, "Sc", 1920, 2130));
   addTimer(t, "uuidA", autoTimer(4, "Sa", 1900, 1930));
   expectMarked("markRemainsSinceEarlier", t, "[][][]", at(1214));

   // the old timer is already recording, it isn't removed anymore

   t = s;
   t.timers["uuidB"][0].inserted = at(1940);
   t.timers["uuidB"][0].assumed = true;
   expectMarked("markBeforeStart", t, "[1>uuidB ]", at(1959));
   expectMarked("markRunning", t, "[]", at(2001));
}

//***************************************************************************
// Main
//***************************************************************************

int main()
{
   expect("liveOneCableUsed", twoCables(true), "Sa", {}, cTunerCheck::trOk, {});
   expect("liveSameKeyShares", twoCables(true), "Sa2", {"Sa"}, cTunerCheck::trOk, {});
   expect("liveBothCables", twoCables(true), "Sb", {"Sa"}, cTunerCheck::trNoLiveTuner, {"Sa", "Sb"});
   expect("liveFreedByOne", twoCables(true), "Sb", {"Sa", "Sa2"}, cTunerCheck::trNoLiveTuner, {"Sb"});
   expect("liveFreedByOther", twoCables(true), "Sa", {"Sa2", "Sb"}, cTunerCheck::trNoLiveTuner, {"Sa", "Sb"});
   expect("otherDeviceConflict", twoCables(true), "Sa", {"Ix", "Iy"}, cTunerCheck::trOk, {});
   expect("liveWithoutKeep", twoCables(false), "Sb", {"Sa"}, cTunerCheck::trOk, {});
   expect("liveIptvUsed", twoCables(true), "Ix", {}, cTunerCheck::trNoLiveTuner, {"Ix"});
   expect("liveOneCable", oneCable(true), "Sa", {}, cTunerCheck::trNoLiveTuner, {"Sa"});
   expect("deviceConflictFirst", oneCable(false), "Sb", {"Sa"}, cTunerCheck::trConflict, {"Sa", "Sb"});
   expect("unknownChannel", twoCables(true), "Zz", {"Sa"}, cTunerCheck::trUnknownChannel, {});
   expect("threeNeedTwoMoves", oneCable(true), "Sc", {"Sa", "Sb"}, cTunerCheck::trConflict, {"Sa", "Sb", "Sc"});

   randomLive();

   fitNoDevices();
   fitUnknownChannel();
   fitNoWakeup();
   fitConflict();
   fitIgnoresItself();
   noSingleMove();
   solvesTwo();
   solvesLive();
   fitLiveTuner();
   fitRunningBefore();
   countOverlap();
   proposalOrder();
   proposalRank();
   rankOfVdr();
   moveRunning();
   fitLoad();
   chooseTests();
   findTests();
   moveTests();
   copyTests();
   movingTests();
   markMovingTests();

   printf("%d passed, %d failed\n", passed, failed);

   return failed ? 1 : 0;
}
