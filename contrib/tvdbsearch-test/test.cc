//
// standalone test of the selection of a series out of the search result of thetvdb.com
//
//   The search results are cut down answers of
//     https://api4.thetvdb.com/v4/search?type=series&language=deu&query=<title>
//

#include <locale.h>
#include <stdio.h>
#include <string.h>

#include "scraper/tvdbscraper/tvdbscraper.h"

const char* logPrefix {""};      // needed by lib/common.c

static int passed {0};
static int failed {0};

static void is(const char* name, int expected, int got)
{
   if (expected == got) { passed++; printf("ok   - %s\n", name); }
   else                 { failed++; printf("FAIL - %s: expected %d, got %d\n", name, expected, got); }
}

static void is(const char* name, const char* expected, const std::string& got)
{
   if (got == expected) { passed++; printf("ok   - %s\n", name); }
   else                 { failed++; printf("FAIL - %s: expected '%s', got '%s'\n", name, expected, got.c_str()); }
}

static int find(const char* title, const char* lang, const char* json)
{
   json_error_t error;
   json_t* jData = json_loads(json, 0, &error);

   if (!jData)
   {
      printf("invalid test data for '%s': %s\n", title, error.text);
      return -1;
   }

   int id = cTVDBScraper::findSeriesId(jData, title, lang);
   json_decref(jData);

   return id;
}

int main()
{
   if (!setlocale(LC_CTYPE, "C.UTF-8"))
      printf("warning: can't set the locale C.UTF-8\n");

   // --------------------------------
   // name in the configured language

   const char* zuTisch = R"J([
      {"tvdb_id": "464195", "name": "Zu Tisch mit Lucie - Kitchen Hacks", "aliases": ["Dans la cuisine de Lucie"],
       "translations": {"deu": "Zu Tisch mit Lucie - Kitchen Hacks", "fra": "Voyage gourmand", "spa": "A la mesa con Lucie"}},
      {"tvdb_id": "140511", "name": "Cuisines des terroirs",
       "translations": {"deu": "Zu Tisch ...", "eng": "Zu Tisch ...", "fra": "Cuisines des terroirs", "spa": "A la mesa en..."}}])J";

   is("translated name, punctuation ignored", 140511, find("Zu Tisch", "deu", zuTisch));
   is("the longer title still finds its own series", 464195, find("Zu Tisch mit Lucie: Kitchen Hacks", "deu", zuTisch));
   is("original name", 140511, find("Cuisines des Terroirs", "fra", zuTisch));
   is("name in another language", 140511, find("A la mesa en", "spa", zuTisch));
   is("exact alias", 464195, find("Dans la cuisine de Lucie", "fra", zuTisch));

   const char* simpsons = R"J([
      {"tvdb_id": "433547", "name": "Die Simson-Bande", "translations": {"deu": "Die Simson-Bande"}},
      {"tvdb_id": "71663", "name": "The Simpsons", "translations": {"deu": "Die Simpsons", "eng": "The Simpsons"}}])J";

   is("translated name behind the first result", 71663, find("Die Simpsons", "deu", simpsons));

   // --------------------------------
   // same name, distinguished by year

   const char* farm = R"J([
      {"tvdb_id": "85109", "name": "Little House on the Prairie (2005)", "translations": {"deu": "Unsere kleine Farm (2005)"}},
      {"tvdb_id": "77921", "name": "Little House on the Prairie", "translations": {"deu": "Unsere kleine Farm"}},
      {"tvdb_id": "459561", "name": "Little House on the Prairie (2026)", "translations": {"deu": "Unsere kleine Farm"}}])J";

   is("name without a year first", 77921, find("Unsere kleine Farm", "deu", farm));
   is("title with the year", 85109, find("Unsere kleine Farm (2005)", "deu", farm));

   const char* onePiece = R"J([
      {"tvdb_id": "392276", "name": "ONE PIECE (2023)", "aliases": ["One Piece"], "translations": {"deu": "One Piece (2023)"}},
      {"tvdb_id": "81797", "name": "ワンピース", "aliases": ["One Piece (1998)"], "translations": {"deu": "One Piece"}}])J";

   is("name before alias", 81797, find("One Piece", "deu", onePiece));
   is("name of non latin letters", 81797, find("ワンピース", "deu", onePiece));

   const char* nils = R"J([
      {"tvdb_id": "334501", "name": "Nils Holgersson (2017)", "translations": {"deu": "Nils Holgersson (2017)"}},
      {"tvdb_id": "342754", "name": "Nils Holgerssons wunderbare Reise", "aliases": ["Nils Holgersson"],
       "translations": {"deu": "Nils Holgerssons wunderbare Reise"}}])J";

   is("name with a year before alias", 334501, find("Nils Holgersson", "deu", nils));

   const char* ghosts = R"J([
      {"tvdb_id": "249106", "name": "Ghosts", "translations": {"eng": "Ghosts"}},
      {"tvdb_id": "400267", "name": "Ghosts (US)", "translations": {"deu": "Ghosts", "eng": "Ghosts (US)"}}])J";

   is("name in our language before original name", 400267, find("Ghosts", "deu", ghosts));
   is("original name without a translation", 249106, find("Ghosts", "fra", ghosts));

   // --------------------------------
   // letters

   const char* letters = R"J([
      {"tvdb_id": "1", "name": "Die Ärzte kommen"},
      {"tvdb_id": "2", "name": "DIE ÄRZTE"},
      {"tvdb_id": "3", "name": "Die Arzte"}])J";

   is("case of umlauts ignored", 2, find("Die Ärzte", "deu", letters));
   is("umlauts aren't ignored", 3, find("Die Arzte", "deu", letters));

   // --------------------------------
   // unchanged search if there is no exact match

   const char* part = R"J([
      {"tvdb_id": "10", "name": "Something else"},
      {"tvdb_id": "11", "name": "Terra X - Ungelöste Fälle der Archäologie"}])J";

   is("part of the name", 11, find("Ungelöste Fälle der Archäologie", "deu", part));
   is("nothing matches, first result", 10, find("Ancient Aliens", "deu", part));
   is("title without letters, first result", 10, find("???", "deu", part));

   // --------------------------------
   // unexpected data

   is("no results", 0, find("Tatort", "deu", "[]"));
   is("names missing or null", 5, find("Tatort", "deu", R"J([{"tvdb_id": "4", "name": null, "aliases": null, "translations": null},
      {"tvdb_id": "5", "translations": {"deu": "Tatort"}, "aliases": [null]}])J"));

   // --------------------------------
   // language codes

   is("language de", "deu", cTVDBScraper::toTvdbLanguage("de"));
   is("language en", "eng", cTVDBScraper::toTvdbLanguage("en"));
   is("language fr", "fra", cTVDBScraper::toTvdbLanguage("fr"));
   is("language nb", "nor", cTVDBScraper::toTvdbLanguage("nb"));
   is("unknown language", "eng", cTVDBScraper::toTvdbLanguage("xx"));

   printf("%d passed, %d failed\n", passed, failed);

   return failed ? 1 : 0;
}
