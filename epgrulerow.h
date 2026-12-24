/*
 * epgrulerow.h: EPG rules and events of the database for lib/epgrules.h
 *
 * See the README file for copyright information and how to reach the author.
 *
 */

#pragma once

#include "lib/db.h"
#include "lib/epgrules.h"

//***************************************************************************
// Rule of a Row of Table epgrules
//***************************************************************************

inline cEpgRule ruleOfRow(cDbRow* row)
{
   cEpgRule r;

   r.id = row->getIntValue("ID");
   r.pos = row->getIntValue("POS");
   r.active = row->getIntValue("ACTIVE");
   r.name = row->getStrValue("NAME");
   r.sources = row->getStrValue("SOURCES");
   r.channels = row->getStrValue("CHANNELS");
   r.condField = row->getStrValue("CONDFIELD");
   r.condPattern = row->getStrValue("CONDPATTERN");
   r.condFlags = row->getStrValue("CONDFLAGS");
   r.field = row->getStrValue("FIELD");
   r.pattern = row->getStrValue("PATTERN");
   r.flags = row->getStrValue("FLAGS");
   r.substitute = row->getIntValue("SUBSTITUTE");
   r.replacement = row->getStrValue("REPLACEMENT");

   return r;
}

//***************************************************************************
// Event of a Row of Table events, with the data as stored
//***************************************************************************

inline cEpgRuleEvent ruleEventOfRow(cDbRow* row)
{
   cEpgRuleEvent e;

   e.source = row->getStrValue("SOURCE");
   e.channelId = row->getStrValue("CHANNELID");
   e.title = row->getStrValue("TITLE");
   e.shortText = row->getStrValue("SHORTTEXT");
   e.description = row->getStrValue("LONGDESCRIPTION");
   e.genre = row->getStrValue("GENRE");
   e.country = row->getStrValue("COUNTRY");
   e.year = row->getStrValue("YEAR");
   e.contents = row->getStrValue("CONTENTS");
   e.rating = row->isNull("PARENTALRATING") ? (int)na : (int)row->getIntValue("PARENTALRATING");

   return e;
}
