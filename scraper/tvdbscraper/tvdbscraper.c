
// API test page:
//    https://thetvdb.github.io/v4-api/

#include <wchar.h>
#include <wctype.h>

#include "tvdbv4.h"
#include "tvdbscraper.h"

// language of the locale (ISO 639-1) -> id of https://api4.thetvdb.com/v4/languages

const std::map<std::string,std::string> cTVDBScraper::languages =
{
   { "af", "afr" },
   { "ar", "ara" },
   { "be", "bel" },
   { "bg", "bul" },
   { "bs", "bos" },
   { "ca", "cat" },
   { "cs", "ces" },
   { "cy", "cym" },
   { "da", "dan" },
   { "de", "deu" },
   { "el", "ell" },
   { "en", "eng" },
   { "es", "spa" },
   { "et", "est" },
   { "eu", "eus" },
   { "fa", "fas" },
   { "fi", "fin" },
   { "fr", "fra" },
   { "ga", "gle" },
   { "gl", "glg" },
   { "he", "heb" },
   { "hi", "hin" },
   { "hr", "hrv" },
   { "hu", "hun" },
   { "hy", "hye" },
   { "id", "ind" },
   { "is", "isl" },
   { "it", "ita" },
   { "ja", "jpn" },
   { "ka", "kat" },
   { "kk", "kaz" },
   { "ko", "kor" },
   { "lb", "ltz" },
   { "lt", "lit" },
   { "lv", "lav" },
   { "mk", "mkd" },
   { "ms", "msa" },
   { "mt", "mlt" },
   { "nb", "nor" },
   { "nl", "nld" },
   { "nn", "nor" },
   { "no", "nor" },
   { "pl", "pol" },
   { "pt", "por" },
   { "ro", "ron" },
   { "ru", "rus" },
   { "sk", "slk" },
   { "sl", "slv" },
   { "sq", "sqi" },
   { "sr", "srp" },
   { "sv", "swe" },
   { "ta", "tam" },
   { "te", "tel" },
   { "th", "tha" },
   { "tr", "tur" },
   { "uk", "ukr" },
   { "ur", "urd" },
   { "vi", "vie" },
   { "zh", "zho" }
};

//***************************************************************************
// Compare Name
//   only letters and digits, ignoring the case, 'Zu Tisch ...' -> 'zutisch'
//***************************************************************************

static std::wstring compareName(const char* name)
{
   std::wstring result;
   mbstate_t state {};
   const char* p {name};
   const char* end {name + strlen(name)};

   while (p < end)
   {
      wchar_t wc {0};
      size_t len = mbrtowc(&wc, p, end - p, &state);

      if (len == (size_t)-1 || len == (size_t)-2 || !len)
      {
         // not valid in this locale, take the byte as it is

         result += (wchar_t)(unsigned char)*p++;
         state = {};
         continue;
      }

      if (iswalnum(wc))
         result += towlower(wc);

      p += len;
   }

   return result;
}

//***************************************************************************
// Without Year
//   thetvdb.com distinguishes series of the same name by a year, 'Heidi (2015)'
//***************************************************************************

static std::string withoutYear(const std::string& name)
{
   size_t len = name.length();

   if (len < 7 || name[len-1] != ')' || name[len-6] != '(')
      return name;

   for (size_t i = len-5; i < len-1; i++)
   {
      if (!isdigit((unsigned char)name[i]))
         return name;
   }

   return name.substr(0, len-6);
}

cTVDBScraper::cTVDBScraper(std::string aLanguage)
{
   language = toTvdbLanguage(aLanguage);
}

cTVDBScraper::~cTVDBScraper()
{
}

int cTVDBScraper::getUpdates(time_t since, std::set<int>& seriesIds)
{
   // https://api4.thetvdb.com/v4/updates?since=1673602620&type=episodes&action=update

   std::map<std::string,std::string> parameters;
   uint page {0};
   bool ready {false};

   parameters["since"] = std::to_string(since);
   parameters["type"] = "episodes";
   parameters["action"] = "update";

   while (!ready)
   {
      parameters["page"] = std::to_string(page++);

      json_t* jResult {};

      if (tvdbV4.get("updates", jResult, &parameters) != success)
         return 0;

      json_t* jData = getObjectFromJson(jResult, "data");
      size_t item {0}; json_t* jItem {};

      if (!jData)
      {
         tell("TvDb: Query updates page %d failed", page);
         continue;
      }

      json_array_foreach(jData, item, jItem)
         seriesIds.insert(getIntFromJson(jItem, "seriesId", 0));

      const char* next = getStringByPath(jResult, "links/next", "");

      if (isEmpty(next) || !strstr(next, "page="))
         ready = true;

      json_decref(jResult);
   }

   return success;
}

cTVDBSeries* cTVDBScraper::scrapByName(const char* seriesName)
{
   int seriesID = readSeriesId(seriesName);

   if (!seriesID)
      return nullptr;

   return new cTVDBSeries(seriesID, language);
}

cTVDBSeries* cTVDBScraper::getSeries(int seriesID)
{
   return new cTVDBSeries(seriesID, language);
}

int cTVDBScraper::connect()
{
   tvdbV4.login(language.c_str());

   return success;
}

int cTVDBScraper::disconnect()
{
   return success;
}

int cTVDBScraper::readSeriesId(const char* seriesName)
{
   // https://api4.thetvdb.com/v4/search?language=deu&query=Bones%20-%20Die%20Knochenj%C3%A4gerin&type=series
   // https://api4.thetvdb.com/v4/search?language=deu&query=Diagnose%3A%20Mord&type=series

   std::map<std::string,std::string> parameters;

   parameters["query"] = seriesName;
   parameters["type"] = "series";
   parameters["language"] = language;

   json_t* jResult {};

   if (tvdbV4.get("search", jResult, &parameters) != success)
      return 0;

   json_t* jData = getObjectFromJson(jResult, "data");

   if (!jData)
   {
      tell("Missing 'data' in result of of call for '%s'", seriesName);
      json_decref(jResult);
      return 0;
   }

   int seriesID = findSeriesId(jData, seriesName, language);

   json_decref(jResult);

   return seriesID;
}

std::string cTVDBScraper::toTvdbLanguage(const std::string& lang)
{
   const auto it = languages.find(lang);

   if (it != languages.end())
      return it->second;

   tell(eloInfo, "TvDb: Language '%s' is not supported, using 'eng'", lang.c_str());

   return "eng";
}

//***************************************************************************
// Find Series Id (in the result of a search)
//   thetvdb.com also finds series which only contain the words of the title,
//   therefore prefer the one with exactly this name:
//    1. name in our language
//    2. original name
//    3. one of these names without the year
//    4. alias
//   Take the first one containing the title only if there is no such series.
//***************************************************************************

int cTVDBScraper::findSeriesId(json_t* jData, const char* seriesName, const std::string& lang)
{
   int seriesID {0};
   size_t index {0};
   json_t* jSeries {};

   const std::wstring title = compareName(seriesName);
   int idByName {0};
   int idWithoutYear {0};
   int idByAlias {0};

   json_array_foreach(jData, index, jSeries)
   {
      int id = atoi(getStringFromJson(jSeries, "tvdb_id", ""));

      if (!id || title.empty())
         continue;

      const char* name = getStringFromJson(jSeries, "name", "");
      const char* translation = getStringFromJson(getObjectFromJson(jSeries, "translations"), lang.c_str(), "");

      if (compareName(translation) == title)
         return id;

      if (!idByName && compareName(name) == title)
         idByName = id;

      if (!idWithoutYear && (compareName(withoutYear(translation).c_str()) == title ||
                             compareName(withoutYear(name).c_str()) == title))
         idWithoutYear = id;

      size_t i {0};
      json_t* jAlias {};

      json_array_foreach(getObjectFromJson(jSeries, "aliases"), i, jAlias)
      {
         const char* alias = json_string_value(jAlias);

         if (!idByAlias && alias && compareName(alias) == title)
            idByAlias = id;
      }
   }

   if (idByName)
      return idByName;

   if (idWithoutYear)
      return idWithoutYear;

   if (idByAlias)
      return idByAlias;

   // no exact match, search a part of the name

   json_array_foreach(jData, index, jSeries)
   {
      // #TODO use LV insted of strstr

      const char* name = getStringFromJson(jSeries, "name", "");

      if (strcasestr(name, seriesName))
      {
         seriesID = atoi(getStringFromJson(jSeries, "tvdb_id", ""));
         // tell(eloInfo, "Found series '%s', id is %d", name, seriesID);
         break;
      }

      json_t* jAliases = getObjectFromJson(jSeries, "aliases");

      if (jAliases)
      {
         size_t i {0};
         json_t* jAlias {};

         json_array_foreach(jAliases, i, jAlias)
         {
            const char* alias = json_string_value(jAlias);

            if (alias && strcasestr(alias, seriesName))
            {
               seriesID = atoi(getStringFromJson(jSeries, "tvdb_id", ""));
               // printf("Found series '%s' by alias '%s', id is %d\n", name, alias, seriesID);
               break;
            }
         }
      }
   }

   // nichts gefunden, ersten treffer verwenden ...

   if (!seriesID)
   {
      jSeries = json_array_get(jData, 0);
      seriesID = atoi(getStringFromJson(jSeries, "tvdb_id", ""));
      tell(eloInfo, "Series '%s' not found by aliases, using first of (%ld) search results -> '%s'(%d)",
           seriesName, json_array_size(jData), getStringFromJson(jSeries, "name", ""), seriesID);
   }

   return seriesID;
}
