#include "core/filter_lists.h"

#include <algorithm>
#include <set>

namespace sill {
namespace {

constexpr FilterList kLists[] = {
    {"easylist", L"https://easylist.to/easylist/easylist.txt", L"EasyList", L"Ads", true, ""},
    {"easyprivacy", L"https://easylist.to/easylist/easyprivacy.txt", L"EasyPrivacy", L"Trackers",
     true, ""},
    {"peter-lowe",
     L"https://pgl.yoyo.org/adservers/"
     L"serverlist.php?hostformat=adblockplus&showintro=0&mimetype=plaintext",
     L"Peter Lowe's list", L"Servers of ads and trackers", true, ""},
    {"ubo-filters", L"https://ublockorigin.github.io/uAssets/filters/filters.min.txt",
     L"uBlock filters", L"Ads, and what the lists above miss", true, ""},
    {"ubo-badware", L"https://ublockorigin.github.io/uAssets/filters/badware.min.txt",
     L"uBlock filters: badware", L"Sites that mislead or harm", true, ""},
    {"ubo-privacy", L"https://ublockorigin.github.io/uAssets/filters/privacy.min.txt",
     L"uBlock filters: privacy", L"More trackers", true, ""},
    {"ubo-quick-fixes", L"https://ublockorigin.github.io/uAssets/filters/quick-fixes.min.txt",
     L"uBlock filters: quick fixes", L"For sites that changed this week", true, ""},
    {"ubo-unbreak", L"https://ublockorigin.github.io/uAssets/filters/unbreak.min.txt",
     L"uBlock filters: unbreak", L"Puts back what the other lists break", true, ""},
    {"ubo-url-tracking", L"https://ublockorigin.github.io/uAssets/filters/privacy-removeparam.txt",
     L"Tracking in addresses", L"Takes the tracking parts out of the addresses of links", false,
     ""},
    {"ubo-cookies", L"https://ublockorigin.github.io/uAssets/filters/annoyances-cookies.txt",
     L"Cookie notices", L"Hides them, and says no where it can", false, ""},
    {"ubo-annoyances", L"https://ublockorigin.github.io/uAssets/filters/annoyances-others.txt",
     L"Annoyances", L"Pop-ups, banners about apps and other clutter", false, ""},
    {"urlhaus", L"https://malware-filter.gitlab.io/urlhaus-filter/urlhaus-filter-online.txt",
     L"Malicious addresses", L"Sites that spread malware, from URLhaus", false, ""},
    // Regional lists, for sites in these languages.
    {"ALB-0",
     L"https://raw.githubusercontent.com/AnXh3L0/blocklist/master/albanian-easylist-addition/"
     L"Albania.txt",
     L"Adblock List for Albania", L"Albanian", false, "sq"},
    {"ara-0", L"https://easylist-downloads.adblockplus.org/Liste_AR.txt", L"Liste AR", L"Arabic",
     false, "ar kab"},
    {"BGR-0", L"https://stanev.org/abp/adblock_bg.txt", L"Bulgarian Adblock list", L"Bulgarian",
     false, "bg mk"},
    {"CHN-0", L"https://filters.adtidy.org/extension/ublock/filters/224.txt", L"AdGuard Chinese",
     L"Chinese", false, "ug zh"},
    {"CZE-0",
     L"https://raw.githubusercontent.com/tomasko126/easylistczechandslovak/master/filters.txt",
     L"EasyList Czech and Slovak", L"Czech and Slovak", false, "cs sk"},
    {"DEU-0", L"https://easylist.to/easylistgermany/easylistgermany.txt", L"EasyList Germany",
     L"German", false, "de dsb hsb lb rm"},
    {"EST-0", L"https://ubo-et.lepik.io/list.txt", L"Eesti saitidele kohandatud filter",
     L"Estonian", false, "et"},
    {"FIN-0",
     L"https://raw.githubusercontent.com/finnish-easylist-addition/finnish-easylist-addition/"
     L"gh-pages/Finland_adb.txt",
     L"Adblock List for Finland", L"Finnish", false, "fi"},
    {"FRA-0", L"https://filters.adtidy.org/extension/ublock/filters/16.txt", L"AdGuard French",
     L"French", false, "ar br ff fr kab lb oc son"},
    {"GRC-0", L"https://www.void.gr/kargig/void-gr-filters.txt", L"Greek AdBlock Filter", L"Greek",
     false, "el"},
    {"HRV-0",
     L"https://raw.githubusercontent.com/DandelionSprout/adfilt/master/SerboCroatianList.txt",
     L"Serbo-Croatian filters", L"Bosnian, Croatian and Serbian", false, "bs hr sr"},
    {"HUN-0", L"https://cdn.jsdelivr.net/gh/hufilter/hufilter@gh-pages/hufilter-ublock.txt",
     L"hufilter", L"Hungarian", false, "hu"},
    {"IDN-0",
     L"https://raw.githubusercontent.com/ABPindo/indonesianadblockrules/master/subscriptions/"
     L"abpindo.txt",
     L"ABPindo", L"Indonesian and Malay", false, "id ms"},
    {"IND-0", L"https://easylist-downloads.adblockplus.org/indianlist.txt", L"IndianList",
     L"Languages of India", false, "as bn gu hi kn ml mr ne pa sat si ta te"},
    {"IRN-0",
     L"https://raw.githubusercontent.com/PersianBlocker/PersianBlocker/main/PersianBlocker.txt",
     L"PersianBlocker", L"Persian", false, "fa ps tg"},
    {"ISL-0", L"https://raw.githubusercontent.com/brave/adblock-lists/master/custom/is.txt",
     L"Icelandic ABP List", L"Icelandic", false, "is"},
    {"ISR-0",
     L"https://raw.githubusercontent.com/easylist/EasyListHebrew/master/EasyListHebrew.txt",
     L"EasyList Hebrew", L"Hebrew", false, "he"},
    {"ITA-0", L"https://easylist-downloads.adblockplus.org/easylistitaly.txt", L"EasyList Italy",
     L"Italian", false, "fur it lij sc"},
    {"JPN-1", L"https://filters.adtidy.org/extension/ublock/filters/7.txt", L"AdGuard Japanese",
     L"Japanese", false, "ja"},
    {"KOR-1",
     L"https://cdn.jsdelivr.net/npm/@filteringdev/filterslists-ko@latest/dist/"
     L"filterslist-uBlockOrigin-classic.txt",
     L"Korean list", L"Korean", false, "ko"},
    {"LTU-0",
     L"https://raw.githubusercontent.com/EasyList-Lithuania/easylist_lithuania/master/"
     L"easylistlithuania.txt",
     L"EasyList Lithuania", L"Lithuanian", false, "lt"},
    {"LVA-0",
     L"https://raw.githubusercontent.com/Latvian-List/adblock-latvian/master/lists/"
     L"latvian-list.txt",
     L"Latvian List", L"Latvian", false, "lv"},
    {"MKD-0",
     L"https://raw.githubusercontent.com/DeepSpaceHarbor/Macedonian-adBlock-Filters/master/"
     L"Filters",
     L"Macedonian adBlock Filters", L"Macedonian", false, "mk"},
    {"NLD-0", L"https://filters.adtidy.org/extension/ublock/filters/8.txt", L"AdGuard Dutch",
     L"Dutch", false, "af fy nl"},
    {"NOR-0", L"https://raw.githubusercontent.com/DandelionSprout/adfilt/master/NorwegianList.txt",
     L"Nordic filters", L"Norwegian, Danish and Icelandic", false, "nb nn no da is"},
    {"POL-0",
     L"https://raw.githubusercontent.com/MajkiIT/polish-ads-filter/master/polish-adblock-filters/"
     L"adblock.txt",
     L"Polish filters", L"Polish", false, "szl pl"},
    {"ROU-1",
     L"https://raw.githubusercontent.com/tcptomato/ROad-Block/master/"
     L"road-block-filters-light.txt",
     L"ROad Block List Light", L"Romanian", false, "ro"},
    {"RUS-0", L"https://raw.githubusercontent.com/easylist/ruadlist/master/RuAdList-uBO.txt",
     L"RU AdList", L"Russian and neighbours", false, "be kk tt ru uz"},
    {"spa-0", L"https://easylist-downloads.adblockplus.org/easylistspanish.txt",
     L"EasyList Spanish", L"Spanish", false, "an ast ca cak es eu gl gn trs quz"},
    {"spa-1", L"https://filters.adtidy.org/extension/ublock/filters/9.txt",
     L"AdGuard Spanish and Portuguese", L"Spanish and Portuguese", false,
     "an ast ca cak es eu gl gn trs pt quz"},
    {"SVN-0", L"https://raw.githubusercontent.com/betterwebleon/slovenian-list/master/filters.txt",
     L"Slovenian List", L"Slovenian", false, "sl"},
    {"SWE-1",
     L"https://raw.githubusercontent.com/lassekongo83/Frellwits-filter-lists/master/"
     L"Frellwits-Swedish-Filter.txt",
     L"Frellwit's Swedish Filter", L"Swedish", false, "sv"},
    {"THA-0",
     L"https://raw.githubusercontent.com/easylist-thailand/easylist-thailand/master/subscription/"
     L"easylist-thailand.txt",
     L"EasyList Thailand", L"Thai", false, "th"},
    {"TUR-0", L"https://filters.adtidy.org/extension/ublock/filters/13.txt", L"AdGuard Turkish",
     L"Turkish", false, "tr"},
    {"UKR-0", L"https://filters.adtidy.org/extension/ublock/filters/23.txt", L"AdGuard Ukrainian",
     L"Ukrainian", false, "uk"},
    {"VIE-1", L"https://raw.githubusercontent.com/abpvn/abpvn/master/filter/abpvn_ublock.txt",
     L"ABPVN List", L"Vietnamese", false, "vi"},
};

bool ForLanguageOf(const FilterList& list, std::string_view language) {
  std::string_view rest = list.languages;
  while (!rest.empty()) {
    const size_t space = rest.find(' ');
    if (rest.substr(0, space) == language) return true;
    rest = space == std::string_view::npos ? std::string_view() : rest.substr(space + 1);
  }
  return false;
}

std::set<std::string_view> Ids(std::string_view chosen) {
  std::set<std::string_view> out;
  while (!chosen.empty()) {
    const size_t comma = chosen.find(',');
    out.insert(chosen.substr(0, comma));
    chosen = comma == std::string_view::npos ? std::string_view() : chosen.substr(comma + 1);
  }
  return out;
}

}  // namespace

std::span<const FilterList> FilterLists() { return kLists; }

bool IsRegional(const FilterList& list) { return !list.languages.empty(); }

bool ForLanguage(const FilterList& list, std::string_view language) {
  return !language.empty() && ForLanguageOf(list, language);
}

std::vector<const FilterList*> ChosenLists(std::string_view chosen, std::string_view language) {
  std::vector<const FilterList*> out;
  const std::set<std::string_view> ids = Ids(chosen);
  for (const FilterList& list : kLists) {
    const bool on = chosen.empty() ? list.on || (!language.empty() && ForLanguageOf(list, language))
                                   : ids.contains(list.id);
    if (on) out.push_back(&list);
  }
  return out;
}

std::string ToggleList(std::string_view chosen, std::string_view language, std::string_view id) {
  std::set<std::string_view> ids;
  for (const FilterList* list : ChosenLists(chosen, language)) ids.insert(list->id);
  if (!ids.erase(id)) ids.insert(id);
  std::string out;
  for (const FilterList& list : kLists) {
    if (!ids.contains(list.id)) continue;
    if (!out.empty()) out += ',';
    out += list.id;
  }
  return out.empty() ? "-" : out;  // none, which is not the same as nothing chosen yet
}

}  // namespace sill
