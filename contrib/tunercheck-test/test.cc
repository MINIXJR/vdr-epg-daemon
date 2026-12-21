/*
 * test.cc - standalone test of cTunerCheck and the fit check (tccfit)
 *
 * See the README file for copyright information
 *
 */

#include <cstdio>
#include <cstdlib>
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

   printf("%d passed, %d failed\n", passed, failed);

   return failed ? 1 : 0;
}
