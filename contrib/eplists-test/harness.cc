// Compare old (sscanf) and new (splitColumns) episode line parsing of
// episode.c over all eplists files given as arguments.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <vector>
#include <algorithm>
enum { success = 0, fail = -1 };
#define TB 1

int getSpecial(const char* line, const char* item, char* content, int max, int* count = 0)
{
   const char* p {};
   unsigned int off = strlen(item) + 1;
   if ((p = strstr(line, item)) && strlen(line) > off)
   {
      snprintf(content, max, "%s", p+off);
      if (count) (*count)++;
      return success;
   }
   return fail;
}

#include "new_helpers.inc"

struct R { bool ok; int se, ep, no; std::string part, ex1, ex2, ex3, comment; };

static std::string fmt(const R& r)
{
   if (!r.ok) return "SKIPPED";
   char b[2000];
   snprintf(b, sizeof(b), "%d|%d|%d|%s|%s|%s|%s|%s", r.se, r.ep, r.no, r.part.c_str(), r.ex1.c_str(), r.ex2.c_str(), r.ex3.c_str(), r.comment.c_str());
   return b;
}

// copy of the old code (upstream 1.4.28)
static R parseOld(const char* line, int exColCount)
{
   char partName[200+TB] {}, comment[200+TB] {}, ex1[250+TB] {}, ex2[250+TB] {}, ex3[250+TB] {};
   int se {0}, ep {0}, no {0};
   R r {}; r.ok = true;
   switch (exColCount)
   {
      case 0: if (sscanf(line, "%d\t%d\t%d\t%200[^\t\n]\t%200[^\t\n]", &se, &ep, &no, partName, comment) < 4) r.ok = false; break;
      case 1: if (sscanf(line, "%d\t%d\t%d\t%200[^\t\n]\t%250[^\t\n]\t%200[^\t\n]", &se, &ep, &no, partName, ex1, comment) < 5) r.ok = false; break;
      case 2: if (sscanf(line, "%d\t%d\t%d\t%200[^\t\n]\t%250[^\t\n]\t%250[^\t\n]\t%200[^\t\n]", &se, &ep, &no, partName, ex1, ex2, comment) < 6) r.ok = false; break;
      case 3: if (sscanf(line, "%d\t%d\t%d\t%200[^\t\n]\t%250[^\t\n]\t%250[^\t\n]\t%250[^\t\n]\t%200[^\t\n]", &se, &ep, &no, partName, ex1, ex2, ex3, comment) < 7) r.ok = false; break;
   }
   r.se = se; r.ep = ep; r.no = no; r.part = partName; r.ex1 = ex1; r.ex2 = ex2; r.ex3 = ex3; r.comment = comment;
   if (r.ok && (!*partName || strcmp(partName, "n.n.") == 0)) r.ok = false;   // not stored either way
   return r;
}

// copy of the new code (episode.c)
static R parseNew(const char* line, int exColCount)
{
   char partName[200+TB] {}, comment[200+TB] {}, ex1[250+TB] {}, ex2[250+TB] {}, ex3[250+TB] {};
   int se {0}, ep {0}, no {0};
   R r {}; r.ok = true;
   const int exCols = std::min(exColCount, 3);
   char* exValues[] = { ex1, ex2, ex3 };
   std::vector<std::string> columns;
   splitColumns(line, columns);
   if (columns.size() < 4 || columns[3].empty()
       || toInt(columns[0], se) != success || toInt(columns[1], ep) != success || toInt(columns[2], no) != success)
   { r.ok = false; return r; }
   columns.resize(std::max(columns.size(), (size_t)(4 + exCols + 1)));
   snprintf(partName, sizeof(partName), "%s", columns[3].c_str());
   for (int i = 0; i < exCols; i++)
      snprintf(exValues[i], sizeof(ex1), "%s", columns[4 + i].c_str());
   snprintf(comment, sizeof(comment), "%s", columns[4 + exCols].c_str());
   r.se = se; r.ep = ep; r.no = no; r.part = partName; r.ex1 = ex1; r.ex2 = ex2; r.ex3 = ex3; r.comment = comment;
   if (strcmp(partName, "n.n.") == 0) r.ok = false;
   return r;
}

int main(int argc, char** argv)
{
   long lines = 0, same = 0, diff = 0, maxEx = 0;
   for (int a = 1; a < argc; a++)
   {
      FILE* f = fopen(argv[a], "r");
      if (!f) continue;
      char buf[10000]; char c1[100] {}, c2[100] {}, c3[100] {}, sn[100] {}; int exColCount = 0;
      while (fgets(buf, sizeof(buf), f))
      {
         buf[strcspn(buf, "\n")] = 0;
         if (strlen(buf) < 4) continue;
         if (buf[0] == '#')
         {
            getSpecial(buf, "# SHORT", sn, 100);
            getSpecial(buf, "# EXTRACOL1", c1, 100, &exColCount);
            getSpecial(buf, "# EXTRACOL2", c2, 100, &exColCount);
            getSpecial(buf, "# EXTRACOL3", c3, 100, &exColCount);
            continue;
         }
         if (!isdigit(buf[0]) || !isdigit(buf[1]) || buf[2] != '\t') continue;
         lines++; if (exColCount > maxEx) maxEx = exColCount;
         std::string o = fmt(parseOld(buf, exColCount)), n = fmt(parseNew(buf, exColCount));
         if (o == n) same++;
         else { diff++; printf("%s (excols %d)\n  line: %s\n  old:  %s\n  new:  %s\n", argv[a], exColCount, buf, o.c_str(), n.c_str()); }
      }
      fclose(f);
   }
   fprintf(stderr, "lines %ld, same %ld, different %ld, max exColCount %ld\n", lines, same, diff, maxEx);
}
