/*
 * tccfit.h
 *
 * See the README file for copyright information
 *
 */

#ifndef __TCCFIT_H
#define __TCCFIT_H

#include <time.h>
#include <limits.h>

#include <string>
#include <map>
#include <set>
#include <vector>

#include "common.h"
#include "tunercheck.h"

//***************************************************************************
// Timer Conflict Check - Fit
//  - checks if a timer fits on a VDR and if moving one timer solves a
//    conflict, without database access (the caller loads the data)
//***************************************************************************

// interval of the timer conflict check, a timer which starts earlier isn't moved anymore
//   since the target VDR has to take it before the start [seconds]

const int tccCheckInterval {15 * 60};

// time for the target VDR to take the copy of a moved timer after its wakeup, it has to boot and
//   compares its recordings and EPG first [seconds]

const int tccTakeTime {2 * tccCheckInterval};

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
   bool recording {false};       // STATE 'R'

   // needed to distribute the timers

   long doneId {0};
   std::string wantedVdr;        // VDR of the search timer ('any' or its UUID), empty without search timer
   bool byEpgd {false};          // SOURCE 'epgd', neither created nor changed by the user
   bool assumed {false};         // taken by its VDR (STATE 'P') and no request open (ACTION 'A')
   time_t inserted {0};
   std::set<std::string> refusedBy;   // VDRs which refused a copy of this timer
};

// a conflict timer which is being moved to the VDR 'vdrUuid', see markMoving()

struct cTccMoving
{
   long timerId {0};
   std::string vdrUuid;
   std::string vdrName;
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
   std::vector<cTccMoving> moving;    // pending moves which solve the conflict, empty if they don't
};

struct cTccVdr
{
   std::string uuid;
   std::string name;
   bool running {false};         // vdrs.STATE 'attached'
   bool hasMac {false};          // can be woken up
   bool target {false};          // can be the target of a move (shared in web, not the row of epgd itself)
};

struct cTccFit
{
   std::string vdrUuid;
   std::string vdrName;
   bool fits {false};
   std::string reason;           // "", "devices", "channel", "conflict", "livetuner", "wakeup" or "running"
   bool wakeup {false};          // VDR is off, epgd wakes it up for the timer
   int load {0};                 // timers of the VDR during the timer (without 'ignoreId')
   std::vector<cTccTimer> conflicting;
};

struct cTccOption
{
   long timerId {0};
   cTccFit fit;
   bool solves {false};          // moving the timer solves the conflict
};

// candidate of a proposal: an option which fits and solves the conflict

struct cTccCandidate
{
   int option {0};               // index in the options of the conflict
   bool fromAny {false};         // timer of a search timer with VDR 'any'
   int rank {INT_MAX};           // position of the target VDR in 'timerVdrOrder', not listed -> INT_MAX
   bool running {false};         // target VDR is running
   int load {0};                 // timers of the target VDR during the timer
};

// all data needed to distribute the timers, by the UUID of the VDR

struct cTccState
{
   std::map<std::string,cTccVdr> vdrs;
   std::map<std::string,cTunerCheck> tuners;
   std::map<std::string,std::vector<cTccTimer>> timers;    // sorted by start time
   std::string order;                                      // parameter 'timerVdrOrder'
   long wakeupHours {0};                                   // parameter 'timerWakeupHours'
};

// a timer to be moved, first it's only copied to the VDR 'toUuid'

struct cTccMove
{
   cTccTimer timer;
   std::string toUuid;
   bool toFixed {false};         // to the fixed VDR of its search timer, else to solve a conflict
};

// a moved timer and its copy at the target VDR, both exist until the target has taken the copy

struct cTccCopy
{
   enum Action
   {
      caWait,
      caDeleteOld,               // copy taken
      caWithdraw                 // not taken in time or the user has changed the old timer
   };

   cTccTimer old;
   cTccTimer copy;
   int action {caWait};
};

// does 'timer' fit on 'vdr' (devices 'tuners') beside its timers 'vdrTimers' (without 'ignoreId'),
//   the caller resolves 'timer.wakeupHours' na to the parameter 'timerWakeupHours'

cTccFit evalFit(const cTccVdr& vdr, cTunerCheck& tuners, const cTccTimer& timer,
                const std::vector<cTccTimer>& vdrTimers, long ignoreId);

// is the timer recording (STATE 'R') or did its start pass already

bool isRunning(const cTccTimer& timer, time_t now);

// fit of moving the conflict timer 'timer' to 'vdr' like evalFit(), a running
//   timer can't be moved (reason 'running', the recording would be stopped)

cTccFit evalMove(const cTccVdr& vdr, cTunerCheck& tuners, const cTccTimer& timer,
                 const std::vector<cTccTimer>& vdrTimers, time_t now);

// can the conflict's VDR (devices 'tuners') receive all timers running at the
//   start of the conflict when the timer 'withoutId' is removed

bool solvesConflict(cTunerCheck& tuners, const cTccConflict& conflict,
                    const std::vector<cTccTimer>& vdrTimers, long withoutId);

// timers of 'vdrTimers' (without 'timer' itself) which overlap [start, end) of 'timer'

int countOverlapping(const cTccTimer& timer, const std::vector<cTccTimer>& vdrTimers);

// position of the VDR 'vdrName' in 'order' (parameter 'timerVdrOrder', VDR names
//   separated by comma), names are trimmed and compared case-insensitive,
//   a VDR not listed (or an empty order) -> INT_MAX, after all listed ones

int vdrRank(const char* order, const char* vdrName);

// order of the proposal candidates: timers of search timers with VDR 'any' first,
//   then the target VDRs in the configured order (rank), then running target VDRs
//   before off ones, then the target with the fewest timers

bool proposalBefore(const cTccCandidate& a, const cTccCandidate& b);

// add 'timer' to the timers of a VDR, following calculations take it into account

void addTimer(cTccState& state, const std::string& vdrUuid, cTccTimer timer);

// VDR for a new timer without a fixed one: the first VDR in the order of proposalBefore() on
//   which it fits. If there is none, first the VDRs which only lack the tuner for live TV, then
//   the ones with a conflict (it will be reported), never an off VDR which can't be woken up.
//   No VDR left (no reception or no published devices) -> 'any'

std::string chooseVdr(cTccState& state, const cTccTimer& timer);

// all conflicts: one can only arise when a timer starts, therefore each start is checked
//   together with the timers running at this time. The priority isn't considered, also a timer
//   which gets its device due to a higher priority stops another recording

std::vector<cTccConflict> findConflicts(cTccState& state);

// moves which solve conflicts, only timers of search timers with VDR 'any' which aren't changed by
//   the user. And moves to the VDR of the search timer if it was changed from 'any' to a fixed one

std::vector<cTccMove> planMoves(cTccState state, time_t now);

// timers with a copy (same done entry, the copy has the higher id) and what to do with them

std::vector<cTccCopy> evalCopies(const cTccState& state, time_t now);

// is the move still in progress, then a conflict of the old timer needn't be reported: until
//   the time at which epgd wakes up the target VDR for the timer plus 'tccTakeTime'

bool isMoving(const cTccState& state, const cTccCopy& c, time_t now);

// remove the timers which are being moved from their old VDR, returns them with their copies
//  - keepRunning: without those already recording, they stay at the old VDR

std::vector<cTccCopy> removeMoving(cTccState& state, time_t now, bool keepRunning = false);

// set 'moving' of the conflicts (found with 'state') which are gone as soon as the pending moves are done

void markMoving(cTccState state, std::vector<cTccConflict>& conflicts, time_t now);

//***************************************************************************
#endif // __TCCFIT_H
