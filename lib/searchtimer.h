/*
 * searchtimer.h
 *
 * See the README file for copyright information
 *
 */

#ifndef __SEARCHTIMER_H
#define __SEARCHTIMER_H

#include <list>
#include <memory>
#include <map>
#include <string>
#include <vector>

#include "common.h"
#include "configuration.h"
#include "db.h"
#include "epgservice.h"
#include "json.h"
#include "tunercheck.h"
#include "tccfit.h"

class Python;

//***************************************************************************
// Search Timer
//***************************************************************************

class cSearchTimer
{
   public:

      using cTccTimer = ::cTccTimer;
      using cTccConflict = ::cTccConflict;

      explicit cSearchTimer(cFrame* aParent);
      ~cSearchTimer();

      int init(const char* confDir);
      int initDb();
      int exitDb();
      int checkConnection();
      int dbConnected(int force = no) { return connection && (!force || connection->check() == success); }

      int modified();  // check if a search timer is modified by user
      int updateSearchTimers(int force = yes, const char* reason = "");
      int checkTimers();
      int hasRejectedTimers() { return recheckRejected || !rejectedTimers.empty(); }
      int reportRejectedTimers();

      int getSearchMatches(cDbRow* searchTimer, json_t* obj, int start = 0, int max = na, int hideDone = no);
      int getDoneFor(cDbRow* searchTimer, cDbRow* useevent, json_t* obj);
      // 'options' (all moves of a conflict timer to another VDR) and 'proposals' (index in
      //   'options', -1 for none) are keyed by the index of the conflict in 'conflicts'

      int getTimerConflicts(std::vector<cTccConflict>& conflicts,
                            std::map<long,std::vector<cTccOption>>* options = nullptr,
                            std::map<long,int>* proposals = nullptr);
      int checkTimerFit(const cTccTimer& timer, long ignoreId, std::vector<cTccFit>& fits);
      std::string tccVdrOrder();
      int checkTimerConflicts(std::string& mailBody);

      // automatic distribution of timers without a fixed VDR (parameter 'timerDistribution')

      bool isDistributionOn();
      std::string vdrForNewTimer(const cTccTimer& timer);
      int distributeTimers();
      int removeCopies(long doneid, long timerid);

   private:

      int loadTccState(cTccState& state);
      void loadTuners(const char* vdrUuid, cTunerCheck& tuners);
      void readTccTimers(std::map<std::string,std::vector<cTccTimer>>& timers);
      void readTccVdrs(std::map<std::string,cTccVdr>& vdrs);
      void loadAllTuners(const std::map<std::string,cTccVdr>& vdrs, std::map<std::string,cTunerCheck>& tuners);
      long tccWakeupHours();
      time_t tccVpsReserve();
      std::string tccMailPart(const std::vector<cTccTimer>& timers);
      void setTccReported(const cTccTimer& timer);

      // timers rejected by checkTimers() since their event is no longer in the EPG,
      //   reported after the search timer run (replaced or not)

      struct RejectedTimer
      {
         long timerId {0};
         long eventId {0};
         long autotimerId {0};
         std::string autotimerName;
         std::string file;
         std::string compTitle;
         std::string compShortText;
         std::string vdrUuid;
         std::string source;
      };

      std::list<RejectedTimer> rejectedTimers;

      const RejectedTimer* findReplacedTimer(const char* file);
      int checkReplacedTimer(int newTimerId, const char* file, const char* channelname);

      cDbStatement* prepareSearchStatement(cDbRow* searchTimer, long useid = 0);
      int matchCriterias(cDbRow* searchTimer, cDbRow* event);
      bool hasTimerOfAiring();
      std::string matchKey();
      int isAlreadyDone(int repeatfields, json_t* obj = 0, int silent = no, long ignoreId = 0);
      int isAlreadyDone(int repeatfields, json_t* obj, int silent, long ignoreId, bool corrected);
      void setDoneTexts();

      // check of a planned timer (current row of timerDb) against its search timer (searchtimerDb)
      //   and the done entries by the actual data of its event (useeventsDb)

      enum RecheckStep { rsMatching, rsHistory };

      int checkTimers(RecheckStep step);
      bool recheckTimer(RecheckStep step);
      bool rejectRechecked(std::string reason);
      int recheckRejected {0};      // timers rejected by the last checkTimers()

      bool isMatching();
      bool isDoneShared(long doneid, long timerid);
      std::string livingTimer(const char* alias);
      bool rejectDone(const char* info);
      int createTimer(int id);

      std::string chooseVdrOfEvent(cDbRow* timerRow);
      int copyTimer(const cTccMove& move);
      int withdrawCopy(const cTccTimer& copy);
      int withdrawCancelledCopies();
      int restoreRefusedDones();
      int closeMissedDones();
      int requestDelete(const cTccTimer& timer);
      void readRefused(cTccState& state);
      int modifyCreateTimer(cDbRow* timerRow, int& newid, int createRetry = no);
      // int rejectTimer(cDbRow* timerRow);
      int modifyTimer(cDbTable* timerDb, TimerAction action);

      // data

      std::unique_ptr<cTccState> distribution;    // only while the search timers are processed

      Python* ptyRecName {};

      cDbConnection* connection {};

      cDbTable* searchtimerDb {};
      cDbTable* useeventsDb {};
      cDbTable* timersDoneDb {};
      cDbTable* timersDoneRulesDb {};
      cDbTable* timerDb {};
      cDbTable* mapDb {};
      cDbTable* vdrDb {};
      cDbTable* vdrDevicesDb {};
      cDbTable* vdrChannelsDb {};
      // cDbTable* messageDb {};

      cDbStatement* selectChannelFromMap {};
      cDbStatement* selectDoneTimer {};
      cDbStatement* selectActiveSearchtimers {};
      cDbStatement* selectSearchtimerMaxModSp {};
      cDbStatement* selectSearchTimerByName {};
      cDbStatement* selectSearchTimerById {};
      // cDbStatement* selectActiveVdrs {};
      cDbStatement* selectAllTimer {};
      cDbStatement* selectRPTimerByEvent {};
      cDbStatement* selectTimerByAiring {};
      cDbStatement* selectTimerByEventId {};
      cDbStatement* selectVdrDevices {};
      cDbStatement* selectAllVdrs {};
      cDbStatement* selectVdrChannels {};
      cDbStatement* selectFailedTimerByEvent {};
      cDbStatement* selectRefusedCopies {};
      cDbStatement* selectUserDeleted {};
      cDbStatement* selectCancelledCopies {};
      cDbStatement* selectEvent {};
      cDbStatement* selectEventByFormerId {};
      cDbStatement* selectEventByChannelTime {};

      cDbValue startValue;
      cDbValue endValue;

      time_t lastSearchTimerUpdate {0};

      static int searchField[];
      static const char* searchFieldName[];
      static int repeadCheckField[];
      static const char* repeadCheckFieldName[];

      cFrame* parent {};
};

//***************************************************************************
#endif // __SEARCHTIMER_H
