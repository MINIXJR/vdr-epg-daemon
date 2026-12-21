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
// Check
//***************************************************************************

cTunerCheck::Result cTunerCheck::check(const std::string& channelId, const std::set<std::string>& parallel,
                                       std::set<std::string>& involved) const
{
   involved.clear();

   if (!isKnown(channelId))
      return trUnknownChannel;

   std::set<std::string> all {parallel};

   all.insert(channelId);

   // for the devices only the channels which compete with 'channelId' are of interest,
   //   a timer at e.g. a IPTV device has no influence on the sat devices

   Demands competing = getCompeting(channelId, getDemands(all));

   if (!isReceivable(competing, {}))
   {
      for (const auto& demand : competing)
         involved.insert(demand.channelIds.begin(), demand.channelIds.end());

      return trConflict;
   }

   if (!keepLiveTuner)
      return trOk;

   // the free tuner for live TV depends on all of them, the IPTV timers too;
   //   a device conflict of the others among themselves is reported for their own timers

   Demands demands = getDemands(all);

   if (!isReceivable(demands, {}) || isLiveFree(demands))
      return trOk;

   // involved are the channels whose removal leaves a free tuner

   bool found {false};

   for (const auto& id : all)
   {
      std::set<std::string> others {all};

      others.erase(id);

      if (isLiveFree(getDemands(others)))
      {
         involved.insert(id);
         found = true;
      }
   }

   if (!found)
      involved = all;

   involved.insert(channelId);

   return trNoLiveTuner;
}

//***************************************************************************
// Get Conflict
//***************************************************************************

std::set<std::string> cTunerCheck::getConflict(const std::string& channelId,
                                               const std::set<std::string>& parallel) const
{
   std::set<std::string> s;

   return check(channelId, parallel, s) >= trConflict ? s : std::set<std::string>{};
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
// Is Live Free
//  - a unit is a bond group or an unbonded device, it is free for live TV
//    only as a whole; looks for free units which receive every channel
//    while the demands get the other devices
//***************************************************************************

bool cTunerCheck::isLiveFree(const Demands& demands) const
{
   std::vector<std::set<int>> units;
   std::map<int,size_t> unitOfGroup;

   for (const auto& d : devices)
   {
      if (!d.second)
      {
         units.push_back({d.first});
         continue;
      }

      auto it = unitOfGroup.find(d.second);

      if (it == unitOfGroup.end())
      {
         unitOfGroup[d.second] = units.size();
         units.push_back({d.first});
      }
      else
         units[it->second].insert(d.first);
   }

   size_t count = units.size();

   if (count >= 8 * sizeof(unsigned long))
      return false;

   // subsets of the units with increasing size

   for (size_t size = 0; size <= count; size++)
   {
      for (unsigned long mask = 0; mask < (1UL << count); mask++)
      {
         if ((size_t)__builtin_popcountl(mask) != size)
            continue;

         std::set<int> liveDevices;

         for (size_t u = 0; u < count; u++)
         {
            if (mask & (1UL << u))
               liveDevices.insert(units[u].begin(), units[u].end());
         }

         bool covers {true};

         for (const auto& channel : channels)
         {
            bool received {false};

            for (const auto& r : channel.second.receivers)
            {
               if (liveDevices.count(r.first))
               {
                  received = true;
                  break;
               }
            }

            if (!received)
            {
               covers = false;
               break;
            }
         }

         if (covers && isReceivable(demands, liveDevices))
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
//  - 'excluded' devices are not used
//***************************************************************************

bool cTunerCheck::isReceivable(const Demands& demands, const std::set<int>& excluded) const
{
   std::map<int,std::set<std::string>> groups;         // bond group -> possible bond keys

   for (const auto& demand : demands)
   {
      for (const auto& r : demand.receivers)
      {
         if (groupOf(r.first) && !excluded.count(r.first))
            groups[groupOf(r.first)].insert(r.second);
      }
   }

   GroupKeys keys;

   return tryGroups(demands, excluded, groups, groups.begin(), keys);
}

bool cTunerCheck::tryGroups(const Demands& demands, const std::set<int>& excluded,
                            const std::map<int,std::set<std::string>>& groups,
                            std::map<int,std::set<std::string>>::const_iterator group, GroupKeys& keys) const
{
   if (group == groups.end())
      return assignDevices(demands, excluded, keys);

   auto next = group;
   ++next;

   for (const auto& key : group->second)
   {
      keys[group->first] = key;

      if (tryGroups(demands, excluded, groups, next, keys))
         return true;
   }

   return false;
}

//***************************************************************************
// Assign Devices
//  - bipartite matching of the demands and the devices
//***************************************************************************

bool cTunerCheck::assignDevices(const Demands& demands, const std::set<int>& excluded, const GroupKeys& keys) const
{
   std::map<int,size_t> assigned;                      // device -> demand

   for (size_t i = 0; i < demands.size(); i++)
   {
      std::set<int> visited;

      if (!assignDevice(i, demands, excluded, keys, visited, assigned))
         return false;
   }

   return true;
}

bool cTunerCheck::assignDevice(size_t demand, const Demands& demands, const std::set<int>& excluded,
                               const GroupKeys& keys, std::set<int>& visited, std::map<int,size_t>& assigned) const
{
   for (const auto& r : demands[demand].receivers)
   {
      if (excluded.count(r.first))
         continue;

      int group = groupOf(r.first);

      if (group && keys.at(group) != r.second)
         continue;

      if (!visited.insert(r.first).second)
         continue;

      auto it = assigned.find(r.first);

      // device is free or its demand can move to another one

      if (it == assigned.end() || assignDevice(it->second, demands, excluded, keys, visited, assigned))
      {
         assigned[r.first] = demand;
         return true;
      }
   }

   return false;
}
