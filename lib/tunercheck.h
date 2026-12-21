/*
 * tunercheck.h
 *
 * See the README file for copyright information
 *
 */

#ifndef __TUNERCHECK_H
#define __TUNERCHECK_H

#include <map>
#include <set>
#include <string>
#include <vector>

//***************************************************************************
// Tuner Check
//  - calculates if the devices of one VDR can receive channels at the same
//    time, works only with the data published by the VDR (tables vdrdevices
//    and vdrchannels) and doesn't know anything about the kind of reception
//***************************************************************************

class cTunerCheck
{
   public:

      enum Result
      {
         trOk,                 // all channels can be received
         trUnknownChannel,     // 'channelId' is not received by any device
         trConflict,           // not enough devices
         trNoLiveTuner         // no free tuner left for live TV
      };

      void addDevice(int device, int bondGroup);
      void addReception(const char* channelId, int device, const char* transponder, const char* bondKey);

      bool hasDevices() const                      { return !devices.empty(); }
      bool isKnown(const std::string& channelId) const { return channels.count(channelId); }

      // keep a tuner free for live TV: for every channel there has to be a free
      //   tuner which receives it, bonded devices are free only as whole group

      void setKeepLiveTuner(bool keep)             { keepLiveTuner = keep; }

      // check if 'channelId' can be received in parallel to 'parallel',
      //   'involved' gets the channels (including 'channelId') which cause the problem

      Result check(const std::string& channelId, const std::set<std::string>& parallel,
                   std::set<std::string>& involved) const;

      // like check(), returns the involved channels of a conflict (trConflict or,
      //   with setKeepLiveTuner(), trNoLiveTuner) or an empty set if all of them can be received

      std::set<std::string> getConflict(const std::string& channelId, const std::set<std::string>& parallel) const;

   private:

      typedef std::map<int,std::string> Receivers;     // device -> bond key

      struct Channel
      {
         std::string transponder;
         Receivers receivers;
      };

      // channels which are received by one device

      struct Demand
      {
         std::string transponder;
         Receivers receivers;
         std::set<std::string> channelIds;
      };

      typedef std::vector<Demand> Demands;
      typedef std::map<int,std::string> GroupKeys;     // bond group -> bond key

      int groupOf(int device) const;
      Demands getDemands(const std::set<std::string>& channelIds) const;
      Demands getCompeting(const std::string& channelId, const Demands& demands) const;
      bool isCompeting(const Demand& a, const Demand& b) const;
      bool isLiveFree(const Demands& demands) const;
      bool isReceivable(const Demands& demands, const std::set<int>& excluded) const;
      bool tryGroups(const Demands& demands, const std::set<int>& excluded,
                     const std::map<int,std::set<std::string>>& groups,
                     std::map<int,std::set<std::string>>::const_iterator group, GroupKeys& keys) const;
      bool assignDevices(const Demands& demands, const std::set<int>& excluded, const GroupKeys& keys) const;
      bool assignDevice(size_t demand, const Demands& demands, const std::set<int>& excluded, const GroupKeys& keys,
                        std::set<int>& visited, std::map<int,size_t>& assigned) const;

      std::map<int,int> devices;                       // device -> bond group (0 not bonded)
      std::map<std::string,Channel> channels;
      bool keepLiveTuner {false};
};

//***************************************************************************
#endif // __TUNERCHECK_H
