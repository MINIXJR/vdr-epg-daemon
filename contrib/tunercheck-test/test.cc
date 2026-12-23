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

   printf("%d passed, %d failed\n", passed, failed);

   return failed ? 1 : 0;
}
