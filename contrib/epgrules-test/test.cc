/*
 * test.cc - standalone test of the EPG rules (lib/epgrules)
 *
 * See the README file for copyright information
 *
 */

#include <cstdio>
#include <cstring>
#include <chrono>
#include <fstream>
#include <sstream>

#include "lib/epgrules.h"

static int passed {0};
static int failed {0};

static void is(const char* name, const std::string& got, const std::string& expected)
{
   if (got == expected)
      passed++;
   else
   {
      failed++;
      printf("FAILED %s: got '%s', expected '%s'\n", name, got.c_str(), expected.c_str());
   }
}

static void is(const char* name, int got, int expected) { is(name, std::to_string(got), std::to_string(expected)); }

// rules from lines of a regexp.conf, all active

static std::vector<cEpgRule> rulesOf(const char* text, const char* sources = "extern")
{
   std::vector<cEpgRule> rules;

   for (auto& l : parseRegexpConf(text))
   {
      if (!l.ok)
         printf("line %d: %s\n", l.line, l.error.c_str());

      l.rule.active = true;
      l.rule.sources = sources;
      l.rule.id = l.line;
      rules.push_back(l.rule);
   }

   return rules;
}

static cEpgRules compiled(const std::vector<cEpgRule>& list)
{
   cEpgRules rules;
   std::vector<std::string> errors;

   rules.set(list, errors);

   for (const auto& e : errors)
      printf("error: %s\n", e.c_str());

   return rules;
}

static cEpgRuleEvent event(const char* title, const char* shortText = "", const char* description = "")
{
   cEpgRuleEvent e;
   e.source = "sngtv";
   e.channelId = "C-1-2-3";
   e.title = title;
   e.shortText = shortText;
   e.description = description;
   return e;
}

//***************************************************************************
// Apply
//***************************************************************************

static void applyTests()
{
   const char* number = "title?shorttext~m/.+/=s/\\s*\\(\\d+(\\/\\d+)?\\)\\s*$//";

   {
      auto r = compiled(rulesOf(number));
      auto e = event("Panda, Gorilla & Co. (358)", "Folge 358");
      std::set<long> used;
      is("titleNumber mask", r.apply(e, &used), rfTitle);
      is("titleNumber", e.title, "Panda, Gorilla & Co.");
      is("titleNumber used", used.size(), 1);
      is("titleNumber shorttext", e.shortText, "Folge 358");

      e = event("Tatort (1/2)", "Teil");
      r.apply(e);
      is("titleNumber fraction", e.title, "Tatort");

      e = event("Panda, Gorilla & Co. (358)");
      used.clear();
      is("conditionFails mask", r.apply(e, &used), 0);
      is("conditionFails", e.title, "Panda, Gorilla & Co. (358)");
      is("conditionFails used", used.size(), 0);
   }

   {
      auto r = compiled(rulesOf("title=m/^(?<title>Tatort)\\s?[:-] (?<shorttext>.*)$/"));
      auto e = event("Tatort: Silvester");
      is("namedGroups mask", r.apply(e), rfTitle | rfShortText);
      is("namedGroups title", e.title, "Tatort");
      is("namedGroups shorttext", e.shortText, "Silvester");
   }

   {
      const char* a = "description?shorttext~m/Episode/=m/.*\\. [A-Z]{3}\\s+(?<pshorttext>\\d{4})$/s\n";
      const char* b = "shorttext=s/^(\\d{4}) Episode (\\d+)$/$1 - Episode $2/\n";
      auto e = event("Lone Star Law", "Episode 10", "Text. USA 2019");
      compiled(rulesOf((std::string(a) + b).c_str())).apply(e);
      is("orderMatters", e.shortText, "2019 - Episode 10");

      e = event("Lone Star Law", "Episode 10", "Text. USA 2019");
      compiled(rulesOf((std::string(b) + a).c_str())).apply(e);
      is("orderMatters reverse", e.shortText, "2019 Episode 10");
   }

   {
      auto r = compiled(rulesOf("shorttext=m/^(?<shorttext>.*?)[[:space:]]?(?<genre>[[:alnum:]-]+),\\s+(?<country>[[:alnum:]\\/]+)\\s+?(?<year>\\d{4})?$/u"));
      auto e = event("X", "Hello World Komödie, Deutschland 2024");
      is("metaFields mask", r.apply(e), rfShortText);
      is("metaFields shorttext", e.shortText, "Hello World");
      is("metaFields genre", e.genre, "Komödie");
      is("metaFields country", e.country, "Deutschland");
      is("metaFields year", e.year, "2024");

      e = event("X", "Hello World Komödie, Deutschland 2024");
      e.genre = "Krimi";
      r.apply(e);
      is("metaFields kept", e.genre, "Krimi");
   }

   {
      auto r = compiled(rulesOf("shorttext=m/(?:Spielfilm|Fernsehfilm)(?<content:16>)/i"));
      auto e = event("X", "spielfilm");
      std::set<long> used;
      is("content mask", r.apply(e, &used), 0);
      is("content", e.contents, "0x10,");
      is("content used", used.size(), 1);
      e.contents = "0x20,";
      r.apply(e);
      is("content kept", e.contents, "0x20,");
   }

   {
      auto r = compiled(rulesOf("shorttext=m/^(?<shorttext>.*?)\\s*ab\\s*(?<rating>\\d+)$/"));
      auto e = event("X", "Text ab 12");
      r.apply(e);
      is("rating", e.rating, 12);
      is("rating shorttext", e.shortText, "Text");
   }

   {
      auto e = event("Titel", "Untertitel");
      is("emptyTitle mask", compiled(rulesOf("title=s/.*//")).apply(e), 0);
      is("emptyTitle", e.title, "Titel");
      is("emptyTitle group mask", compiled(rulesOf("title=m/^(?<shorttext>.*)(?<title>)$/")).apply(e), 0);
      is("emptyTitle group", e.title + "/" + e.shortText, "Titel/Untertitel");
      is("emptyShortText mask", compiled(rulesOf("shorttext=s/.*//")).apply(e), rfShortText);
      is("emptyShortText", e.shortText, "");
   }

   {
      auto e = event("alt");
      is("source other", compiled(rulesOf("title=s/alt/neu/", "xmltv")).apply(e), 0);
      is("source list", compiled(rulesOf("title=s/alt/neu/", "xmltv,sngtv")).apply(e), rfTitle);
      e = event("alt");
      e.source = "vdr";
      is("source extern without vdr", compiled(rulesOf("title=s/alt/neu/")).apply(e), 0);
      is("source vdr", compiled(rulesOf("title=s/alt/neu/", "extern,vdr")).apply(e), rfTitle);
      e = event("alt");
      is("channel other", compiled(rulesOf("S19.2E-1-1-1:title=s/alt/neu/")).apply(e), 0);
      is("channel list", compiled(rulesOf("S19.2E-1-1-1,C-1-2-3-0:title=s/alt/neu/")).apply(e), rfTitle);

      auto inactive = rulesOf("title=s/neu/alt/");
      inactive[0].active = false;
      auto r = compiled(inactive);
      is("inactive", r.apply(e), 0);
      is("inactive empty", r.empty(), 1);
   }

   {
      auto e = event("T\xc2\xa0" "Ü", "", "Text");
      compiled(rulesOf("title=s/\\xc2\\xa0/ /g\ndescription=s/^/\\n/\ndescription=s/^/Originaltitel: /")).apply(e);
      is("newline title", e.title, "T Ü");
      is("newline", e.description, "Originaltitel: \nText");

      e = event("a a a");
      compiled(rulesOf("title=s/a/b/")).apply(e);
      is("first only", e.title, "b a a");
      compiled(rulesOf("title=s/a/langer Text der den Puffer sprengt/g")).apply(e);
      is("global", e.title, "b langer Text der den Puffer sprengt langer Text der den Puffer sprengt");

      e = event("x");
      std::string big(4000, 'b');
      compiled(rulesOf(("title=s/x/" + big + "/").c_str())).apply(e);
      is("growing buffer", e.title == big, 1);
   }

   {
      // append and prepend, also to an empty field, groups without a match are skipped

      auto e = event("T", "", "Info");
      compiled(rulesOf("description=m/^(?<ashorttext>Info)(?<title>nie)?$/")).apply(e);
      is("append to empty", e.shortText, "Info");
      is("unset group", e.title, "T");
      compiled(rulesOf("description=m/^(?<ashorttext>Info)$/")).apply(e);
      is("append", e.shortText, "Info Info");
   }

   {
      cEpgRule bad, good;
      std::string error;
      std::vector<std::string> errors;
      cEpgRules r;
      auto e = event("alt");

      bad.active = good.active = true;
      bad.name = "kaputt";
      bad.field = good.field = "title";
      bad.pattern = "(abc";
      good.pattern = "alt";
      good.replacement = "neu";
      good.substitute = true;

      is("invalidPattern", cEpgRules::check(bad, error) == success, 0);
      is("invalidPattern text", error.empty(), 0);
      is("valid", cEpgRules::check(good, error), success);
      is("invalidPattern set", r.set({bad, good}, errors), fail);
      is("invalidPattern errors", errors.size(), 1);
      is("invalidPattern name", errors[0].find("kaputt") != std::string::npos, 1);
      is("invalidPattern others", r.apply(e), rfTitle);

      auto rejected = [&](cEpgRule x) { std::string s; return cEpgRules::check(x, s) != success && !s.empty(); };
      cEpgRule x = good;
      x.field = "starttime";    is("unknown field", rejected(x), 1);
      x.field = "title,foo";    is("unknown second field", rejected(x), 1);
      x.field = "";             is("without field", rejected(x), 1);
      x.field = "title,shorttext"; is("two fields", rejected(x), 0);
      x.substitute = false; x.pattern = "(?<title>a)"; is("groups of two fields", rejected(x), 1);
      x = good; x.condField = "foo"; x.condPattern = "a"; is("unknown condition field", rejected(x), 1);
      x = good; x.condField = "title";                    is("condition without pattern", rejected(x), 1);
      x = good; x.flags = "q";                            is("unknown flag", rejected(x), 1);
      x = good; x.replacement = "$9";                     is("unknown group in replacement", rejected(x), 1);
      x = good; x.pattern = "";                           is("empty pattern", rejected(x), 1);
      x = good; x.substitute = false;                     is("group rule without group", rejected(x), 1);
   }

   {
      auto r = compiled(rulesOf("title=s/(a+)+$/x/"));
      auto start = std::chrono::steady_clock::now();
      std::string text = std::string(5000, 'a') + "b";

      for (int i = 0; i < 3; i++)
      {
         auto e = event(text.c_str());
         is("expensivePattern mask", r.apply(e), 0);
         is("expensivePattern", e.title == text, 1);
      }

      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
      is("expensivePattern time", ms < 1000, 1);
      is("expensivePattern one warning", r.takeWarnings().size(), 1);
      is("expensivePattern warning taken", r.takeWarnings().size(), 0);
   }

   // several fields

   {
      auto rules = rulesOf("title=s/a/b/g");
      auto e = event("aXa", "a", "Tag");
      rules[0].field = "title,shorttext,description";
      is("fields mask", compiled(rules).apply(e), rfTitle | rfShortText | rfDescription);
      is("fields", e.title + "|" + e.shortText + "|" + e.description, "bXb|b|Tbg");

      e = event("x", "a", "x");
      is("one of the fields", compiled(rules).apply(e), rfShortText);

      rules[0].field = "title,description";
      e = event("a", "a", "a");
      compiled(rules).apply(e);
      is("not the other field", e.title + e.shortText + e.description, "bab");

      // the condition is checked once, before the first field is changed

      rules[0].condField = "title";
      rules[0].condPattern = "a";
      e = event("a", "", "a");
      compiled(rules).apply(e);
      is("condition with one of the fields", e.title + e.description, "bb");

      // the title can't be emptied, the other field can

      rules = rulesOf("title=s/.+//");
      rules[0].field = "title,shorttext";
      e = event("Titel", "Unter", "");
      is("title not emptied mask", compiled(rules).apply(e), rfShortText);
      is("title not emptied", e.title + "|" + e.shortText, "Titel|");
   }

   // cheap for nearly all events, very slow for some long texts

   {
      auto r = compiled(rulesOf("title=s/\\w+.*\\w+\\s*\\(\\d+\\)$/x/"));
      std::string text;

      while (text.length() < 4000)
         text += "ein Satz mit Wort ";

      text += "(12) (Wdh)";

      for (int i = 0; i < 50000; i++)
      {
         auto e = event("Titel");
         r.apply(e);
      }

      auto start = std::chrono::steady_clock::now();

      for (int i = 0; i < 30; i++)
      {
         auto e = event(text.c_str());
         r.apply(e);
      }

      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
      is("rarely slow pattern, time", ms < 5000, 1);
      is("rarely slow pattern, reported", r.tooExpensive().size(), 1);
   }

   // below the match limit of PCRE2, but slow

   {
      auto r = compiled(rulesOf("title=s/(.+) - (.+)[:] (\\d+)$/x/\ntitle=s/^/X /"));
      std::string text;

      while (text.length() < 3000)
         text += "ein Satz - mit Strich ";

      auto start = std::chrono::steady_clock::now();
      auto e = event(text.c_str());

      for (int i = 0; i < 2000; i++)
      {
         e = event(text.c_str());
         r.apply(e);
      }

      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
      is("slowPattern time", ms < 5000, 1);
      is("slowPattern reported", r.tooExpensive().size(), 1);
      is("slowPattern warnings (match limit, switched off)", r.takeWarnings().size(), 2);
      is("slowPattern other rules work", e.title == "X " + text, 1);
   }

   {
      auto r = compiled(rulesOf("title=s/[–„“]//g\ntitle=s/x$/y/\nshorttext=m/^(?<rating>\\d+)$/"));
      auto e = event("Die „Ärzte“ … – x");
      e.shortText = "99999999999";
      r.apply(e);
      is("utf8 without the flag u", e.title, "Die „Ärzte“ … – y");
      is("utf8 warning", r.takeWarnings().size(), 1);
      e = event("Die „Ärzte“ … – x");
      compiled(rulesOf("title=s/[–„“]//gu\ntitle=s/ärzte/Doktoren/iu")).apply(e);
      is("utf8 with the flag u", e.title, "Die Doktoren …  x");
      is("rating out of range", e.rating, na);
   }
}

//***************************************************************************
// Read a regexp.conf
//***************************************************************************

static void parseTests()
{
   auto l = parseRegexpConf("# Real Life\n"
                            "shorttext=s/ Real Life / Real-Life-/ug\n"
                            "\n"
                            "#title=s/a/b/\n"
                            "shorttext?title~m/^Detektiv$/i=m/^.*?\\s*\\/\\s*(?<pdescription>.*)$/\r\n"
                            "!title=s/x//\n"
                            "S19.2E-1-1039-10376-0:description=s/^/\\n/\n"
                            "5:title=s/a/b/\n"
                            "title\n"
                            "foo=s/a/b/\n"
                            "title=s/a\n"
                            "title=m/(a/\n");

   is("count", l.size(), 9);
   is("simple", l[0].ok, 1);
   is("simple name", l[0].rule.name, "Real Life");
   is("simple line", l[0].line, 2);
   is("simple pattern", l[0].rule.pattern + "|" + l[0].rule.replacement + "|" + l[0].rule.flags, " Real Life | Real-Life-|ug");
   is("simple inactive", l[0].rule.active, 0);
   is("simple sources", l[0].rule.sources, "extern");
   is("escapedSlash", l[1].rule.pattern, "^.*?\\s*\\/\\s*(?<pdescription>.*)$");
   is("escapedSlash substitute", l[1].rule.substitute, 0);
   is("name without comment", l[1].rule.name, "Untertitel: ^.*?\\s*\\/\\s*(?<pdescription>.*)$");
   is("condition", l[1].rule.condField + "|" + l[1].rule.condPattern + "|" + l[1].rule.condFlags, "title|^Detektiv$|i");
   is("disabled", l[2].ok, 1);
   is("replacementEmpty", l[2].rule.replacement, "");
   is("channel", l[3].rule.channels, "S19.2E-1-1039-10376");
   is("channelNumber", l[4].ok, 0);
   is("garbage", l[5].ok, 0);
   is("unknown field", l[6].ok, 0);
   is("not closed", l[7].ok, 0);
   is("invalid pattern", l[8].ok, 0);

   for (const auto& x : l)
      if (!x.ok)
         is("error text", x.error.empty(), 0);

   // names

   auto name = [](const char* text) { auto l = parseRegexpConf(text); return l.empty() ? std::string("-") : l.back().rule.name; };

   is("whole comment", name("# erste Zeile,\n# # zweite Zeile\ntitle=s/a/b/\n"), "erste Zeile, zweite Zeile");
   is("disabled rule inside of the comment", name("# Text\n#title=s/x/y/\ntitle=s/a/b/\n"), "Text");
   is("comment after a separator", name("# alt\n# -----\n# neu\ntitle=s/a/b/\n"), "neu");
   is("comment after a headline", name("##### Teil 1 #####\n# neu\ntitle=s/a/b/\n"), "neu");
   is("comment of an other rule", name("# alt\ntitle=s/a/b/\ntitle=s/c/d/\n"), "Titel: c → d");
   is("without comment, delete", name("shorttext=s/ab//\n"), "Untertitel: ab löschen");
   is("long comment", name(("# " + std::string(60, 'x') + " " + std::string(60, 'y') + "\ntitle=s/a/b/\n").c_str()), std::string(60, 'x') + "…");
   is("long word", name(("# " + std::string(60, 'x') + std::string(60, 'y') + "\ntitle=s/a/b/\n").c_str()), std::string(60, 'x') + std::string(37, 'y') + "…");

   // the same rule for several fields

   auto fields = [](const char* text)
   {
      std::string s;
      for (const auto& x : parseRegexpConf(text)) s += (s.empty() ? "" : " ") + (x.ok ? x.rule.field : "-");
      return s;
   };

   is("merged", fields("# NBSP\ntitle=s/a/b/g\nshorttext=s/a/b/g\ndescription=s/a/b/g\n"), "title,shorttext,description");
   is("merged, name and line", name("# NBSP\ntitle=s/a/b/g\nshorttext=s/a/b/g\n"), "NBSP");
   is("merged, order of the fields", fields("description=s/a/b/\ntitle=s/a/b/\n"), "title,description");
   is("merged, name without comment", name("title=s/a/b/\nshorttext=s/a/b/\n"), "Titel, Untertitel: a → b");
   is("same field twice", fields("title=s/a/b/\ntitle=s/a/b/\n"), "title title");
   is("other flags", fields("title=s/a/b/g\nshorttext=s/a/b/\n"), "title shorttext");
   is("other channel", fields("C-1-2-3:title=s/a/b/\nshorttext=s/a/b/\n"), "title shorttext");
   is("other rule between", fields("title=s/a/b/\ntitle=s/c/d/\nshorttext=s/a/b/\n"), "title title shorttext");
   is("own comment", fields("title=s/a/b/\n# nur hier\nshorttext=s/a/b/\n"), "title shorttext");
   is("groups", fields("title=m/(?<year>1)/\nshorttext=m/(?<year>1)/\n"), "title shorttext");
   is("condition", fields("title?description~m/x/=s/a/b/\nshorttext?description~m/x/=s/a/b/\n"), "title,shorttext");
   is("condition with a changed field", fields("title?title~m/a/=s/a/b/\nshorttext?title~m/a/=s/a/b/\n"), "title shorttext");
}

//***************************************************************************
// Placeholder {title}
//***************************************************************************

static void titleTests()
{
   const char* line = "shorttext=s/^{title}(?:[\\s:|\\/]+|$)//iu";

   auto apply = [](const char* rule, cEpgRuleEvent e)
   {
      compiled(rulesOf(rule)).apply(e);
      return e.shortText;
   };

   is("title in front", apply(line, event("Die Mumie", "Die Mumie Action, USA 1999")), "Action, USA 1999");
   is("title and colon", apply(line, event("Tatort", "Tatort: Silvester")), "Silvester");
   is("title only", apply(line, event("Galileo", "Galileo")), "");
   is("other case", apply(line, event("ÄRZTE", "Ärzte | Folge 1")), "Folge 1");
   is("part of a word", apply(line, event("News", "Newsroom")), "Newsroom");
   is("compound word", apply(line, event("News", "News-Magazin")), "News-Magazin");
   is("not in front", apply(line, event("Mumie", "Die Mumie")), "Die Mumie");
   is("without title", apply(line, event("", " Folge 1")), " Folge 1");
   is("special characters", apply(line, event("$ (1/2) [a] {title} *+?.^|\\E", "$ (1/2) [a] {title} *+?.^|\\E Folge")), "Folge");
   is("flag x", apply("shorttext=s/^ {title} \\s+ //x", event("A #b", "A #b c")), "c");
   is("flag x, byte 0x85", apply("shorttext=s/^{title}\\s+//x", event("Ångström", "Ångström Folge")), "Folge");
   is("flags xu, U+0085 and U+200E", apply("shorttext=s/^{title}\\s+//xu", event("a\u0085b\u200Ec", "a\u0085b\u200Ec Folge")), "Folge");
   is("reference to the group title", apply("shorttext=s/^(?<title>\\w+) \\k{title}$/$1/", event("x", "ab ab")), "ab");
   is("escaped brace", apply("shorttext=s/^\\{title}//", event("x", "{title}y")), "y");
   is("escaped backslash", apply("shorttext=s/^\\\\{title}//", event("x", "\\xy")), "y");
   is("group numbers", apply("shorttext=s/^(\\w+) {title} (\\w+)$/$2 $1/", event("(x)", "a (x) b")), "b a");
   is("quantifier", apply("shorttext=s/^{title}?-//", event("ab", "a-b")), "a-b");
   is("quantifier, without the title", apply("shorttext=s/^{title}?-//", event("ab", "-b")), "b");
   is("condition", apply("shorttext?shorttext~m/^{title}/=s/$/!/", event("ab", "ab c")), "ab c!");
   is("condition fails", apply("shorttext?shorttext~m/^{title}/=s/$/!/", event("ab", "c")), "c");

   // the title as left by the rules before, one rule with changing titles

   {
      auto r = compiled(rulesOf((std::string("title=s/ \\(\\d+\\)$//\n") + line).c_str()));
      auto e = event("Panda (3)", "Panda Folge 3");
      is("changed title mask", r.apply(e), rfTitle | rfShortText);
      is("changed title", e.shortText, "Folge 3");
      e = event("Tatort", "Tatort Silvester");
      r.apply(e);
      is("next title", e.shortText, "Silvester");
      e = event("Panda", "Tatort Silvester");
      r.apply(e);
      is("not the last title", e.shortText, "Tatort Silvester");
   }

   // the title itself can't be removed

   {
      auto e = event("Tatort", "x");
      is("never empty", compiled(rulesOf("title=s/{title}//")).apply(e), 0);
   }

   {
      auto r = compiled(rulesOf("shorttext=m/^{title} (?<shorttext>.*)$/"));
      auto e = event("Dune", "Dune Teil 2");
      r.apply(e);
      is("named groups", e.shortText, "Teil 2");
   }

   // broken pattern, a title which isn't UTF-8

   {
      cEpgRule rule;
      std::string error;
      rule.field = "shorttext";
      rule.substitute = true;
      rule.pattern = "{title}(";
      is("broken", cEpgRules::check(rule, error), fail);

      auto r = compiled(rulesOf(line));
      auto e = event("a\xff", "a\xff b");
      is("invalid title", r.apply(e), 0);
      is("invalid title warning", r.takeWarnings().size(), 1);
   }

   // effort

   {
      auto r = compiled(rulesOf(line));
      const auto start = std::chrono::steady_clock::now();

      for (int i = 0; i < 50000; i++)
      {
         auto e = event(("Eine ziemlich lange Sendung " + std::to_string(i)).c_str(), "Untertitel");
         r.apply(e);
      }

      const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
      printf("{title}: 50000 titles in %d ms\n", (int)ms);
      is("effort", r.tooExpensive().size(), 0);
   }
}

int main(int argc, char** argv)
{
   applyTests();
   titleTests();
   parseTests();

   if (argc > 1)
   {
      std::ifstream file(argv[1]);
      std::stringstream text;
      int bad {0};

      text << file.rdbuf();
      auto lines = parseRegexpConf(text.str());

      for (const auto& l : lines)
      {
         if (!l.ok)
         {
            bad++;
            printf("line %d: %s\n", l.line, l.error.c_str());
         }
      }

      printf("'%s': %zu rules, %d with errors\n", argv[1], lines.size(), bad);
   }

   printf("%d passed, %d failed\n", passed, failed);

   return failed ? 1 : 0;
}
