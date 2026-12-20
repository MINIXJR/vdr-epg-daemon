/*
 * tunercheck.c
 *
 * See the README file for copyright information
 *
 */

#include "tunercheck.h"

//***************************************************************************
// Add Device / Reception
//***************************************************************************

void cTunerCheck::addDevice(int device, int bondGroup)
{
   devices[device] = bondGroup;
}

void cTunerCheck::addReception(const char* channelId, int device, const char* transponder, const char* bondKey)
{
   if (!devices.count(device))
      return;

   Channel& channel = channels[channelId];

   channel.transponder = transponder;
   channel.receivers[device] = bondKey;
}

int cTunerCheck::groupOf(int device) const
{
   auto it = devices.find(device);

   return it != devices.end() ? it->second : 0;
}

//***************************************************************************
// Get Conflict
//***************************************************************************

std::set<std::string> cTunerCheck::getConflict(const std::string& channelId,
                                               const std::set<std::string>& parallel) const
{
   std::set<std::string> conflict;
   std::set<std::string> all {parallel};

   all.insert(channelId);

   // only the channels which compete with 'channelId' are of interest,
   //   a timer at e.g. a IPTV device has no influence on the sat devices

   Demands competing = getCompeting(channelId, getDemands(all));

   if (!isReceivable(competing))
   {
      for (const auto& demand : competing)
         conflict.insert(demand.channelIds.begin(), demand.channelIds.end());
   }

   return conflict;
}

//***************************************************************************
// Get Demands
//  - channels of the same transponder share one device
//***************************************************************************

cTunerCheck::Demands cTunerCheck::getDemands(const std::set<std::string>& channelIds) const
{
   Demands demands;

   for (const auto& id : channelIds)
   {
      auto it = channels.find(id);

      if (it == channels.end())
         continue;

      const Channel& channel = it->second;
      bool shared {false};

      for (auto& demand : demands)
      {
         if (demand.transponder != channel.transponder)
            continue;

         // only devices which can receive all of them

         Receivers common;

         for (const auto& r : demand.receivers)
         {
            if (channel.receivers.count(r.first))
               common.insert(r);
         }

         if (common.empty())
            continue;

         demand.receivers.swap(common);
         demand.channelIds.insert(id);
         shared = true;
         break;
      }

      if (!shared)
         demands.push_back({channel.transponder, channel.receivers, {id}});
   }

   return demands;
}

//***************************************************************************
// Get Competing
//  - demands which depend directly or indirectly on the devices of 'channelId'
//***************************************************************************

cTunerCheck::Demands cTunerCheck::getCompeting(const std::string& channelId, const Demands& demands) const
{
   Demands competing;
   std::vector<bool> taken(demands.size(), false);

   for (size_t i = 0; i < demands.size(); i++)
   {
      if (demands[i].channelIds.count(channelId))
      {
         competing.push_back(demands[i]);
         taken[i] = true;
      }
   }

   for (size_t c = 0; c < competing.size(); c++)
   {
      for (size_t i = 0; i < demands.size(); i++)
      {
         if (!taken[i] && isCompeting(competing[c], demands[i]))
         {
            competing.push_back(demands[i]);
            taken[i] = true;
         }
      }
   }

   return competing;
}

bool cTunerCheck::isCompeting(const Demand& a, const Demand& b) const
{
   for (const auto& ra : a.receivers)
   {
      for (const auto& rb : b.receivers)
      {
         if (ra.first == rb.first || (groupOf(ra.first) && groupOf(ra.first) == groupOf(rb.first)))
            return true;
      }
   }

   return false;
}

//***************************************************************************
// Is Receivable
//  - each demand needs its own device, bonded devices share one cable and
//    can only be used at the same time with the same bond key (polarization
//    and band, respectively the DiSEqC commands)
//***************************************************************************

bool cTunerCheck::isReceivable(const Demands& demands) const
{
   std::map<int,std::set<std::string>> groups;         // bond group -> possible bond keys

   for (const auto& demand : demands)
   {
      for (const auto& r : demand.receivers)
      {
         if (groupOf(r.first))
            groups[groupOf(r.first)].insert(r.second);
      }
   }

   GroupKeys keys;

   return tryGroups(demands, groups, groups.begin(), keys);
}

bool cTunerCheck::tryGroups(const Demands& demands, const std::map<int,std::set<std::string>>& groups,
                            std::map<int,std::set<std::string>>::const_iterator group, GroupKeys& keys) const
{
   if (group == groups.end())
      return assignDevices(demands, keys);

   auto next = group;
   ++next;

   for (const auto& key : group->second)
   {
      keys[group->first] = key;

      if (tryGroups(demands, groups, next, keys))
         return true;
   }

   return false;
}

//***************************************************************************
// Assign Devices
//  - bipartite matching of the demands and the devices
//***************************************************************************

bool cTunerCheck::assignDevices(const Demands& demands, const GroupKeys& keys) const
{
   std::map<int,size_t> assigned;                      // device -> demand

   for (size_t i = 0; i < demands.size(); i++)
   {
      std::set<int> visited;

      if (!assignDevice(i, demands, keys, visited, assigned))
         return false;
   }

   return true;
}

bool cTunerCheck::assignDevice(size_t demand, const Demands& demands, const GroupKeys& keys,
                               std::set<int>& visited, std::map<int,size_t>& assigned) const
{
   for (const auto& r : demands[demand].receivers)
   {
      int group = groupOf(r.first);

      if (group && keys.at(group) != r.second)
         continue;

      if (!visited.insert(r.first).second)
         continue;

      auto it = assigned.find(r.first);

      // device is free or its demand can move to another one

      if (it == assigned.end() || assignDevice(it->second, demands, keys, visited, assigned))
      {
         assigned[r.first] = demand;
         return true;
      }
   }

   return false;
}
