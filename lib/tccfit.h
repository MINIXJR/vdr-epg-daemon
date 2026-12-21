/*
 * tccfit.h
 *
 * See the README file for copyright information
 *
 */

#ifndef __TCCFIT_H
#define __TCCFIT_H

#include <time.h>

#include <string>
#include <vector>

#include "common.h"
#include "tunercheck.h"

//***************************************************************************
// Timer Conflict Check - Fit
//  - checks if a timer fits on a VDR and if moving one timer solves a
//    conflict, without database access (the caller loads the data)
//***************************************************************************

struct cTccTimer
{
   long id {0};
   std::string vdrUuid;
   std::string vdrName;
   std::string channelId;
   std::string file;
   int begin {0};                // HHMM
   int end {0};                  // HHMM
   time_t startTime {0};
   time_t endTime {0};
   bool reported {false};
   int wakeupHours {na};         // hours to wake up the VDR before the start, na -> parameter, 0 -> never
   bool fromAny {false};         // created by a search timer with VDR 'any'
};

struct cTccConflict
{
   enum Kind
   {
      ckDevices,                 // not enough devices
      ckLiveTuner                // no tuner left for live TV
   };

   std::string vdrUuid;
   std::string vdrName;
   time_t startTime {0};         // start of the timer which can't get a device
   int kind {ckDevices};
   std::vector<cTccTimer> timers;
};

struct cTccVdr
{
   std::string uuid;
   std::string name;
   bool running {false};         // vdrs.STATE 'attached'
   bool hasMac {false};          // can be woken up
};

struct cTccFit
{
   std::string vdrUuid;
   std::string vdrName;
   bool fits {false};
   std::string reason;           // "", "devices", "channel", "conflict", "livetuner" or "wakeup"
   bool wakeup {false};          // VDR is off, epgd wakes it up for the timer
   std::vector<cTccTimer> conflicting;
};

struct cTccOption
{
   long timerId {0};
   cTccFit fit;
   bool solves {false};          // moving the timer solves the conflict
};

// does 'timer' fit on 'vdr' (devices 'tuners') beside its timers 'vdrTimers' (without 'ignoreId'),
//   the caller resolves 'timer.wakeupHours' na to the parameter 'timerWakeupHours'

cTccFit evalFit(const cTccVdr& vdr, cTunerCheck& tuners, const cTccTimer& timer,
                const std::vector<cTccTimer>& vdrTimers, long ignoreId);

// can the conflict's VDR (devices 'tuners') receive all timers running at the
//   start of the conflict when the timer 'withoutId' is removed

bool solvesConflict(cTunerCheck& tuners, const cTccConflict& conflict,
                    const std::vector<cTccTimer>& vdrTimers, long withoutId);

//***************************************************************************
#endif // __TCCFIT_H
