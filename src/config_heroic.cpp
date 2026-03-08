/**
 * @file src/config_heroic.cpp
 * @brief Heroic integration configuration parsing.
 */

#include "config_heroic.h"

#include "src/config.h"
#include "src/confighttp.h"
#include "src/file_handler.h"
#include "src/logging.h"
#include "src/platform/common.h"
#include "src/utility.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <vector>

namespace nlohmann {
  namespace detail {
    template<>
    struct adl_serializer<config::id_name_t> {
      static void to_json(json &j, const config::id_name_t &value) {
        j = json::object();
        j["id"] = value.id;
        j["name"] = value.name;
      }

      static void from_json(const json &j, config::id_name_t &value) {
        value.id = j.value("id", std::string());
        value.name = j.value("name", std::string());
      }
    };
  }  // namespace detail
}  // namespace nlohmann

namespace fs = std::filesystem;
using namespace std::literals;

namespace config {

  heroic_t heroic;

  static bool to_bool(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
      return (char) std::tolower(c);
    });
    return s == "true" || s == "yes" || s == "enable" || s == "enabled" || s == "on" || s == "1";
  }

  static void erase_take(std::unordered_map<std::string, std::string> &vars, const std::string &name, std::string &out) {
    auto it = vars.find(name);
    if (it == vars.end()) {
      return;
    }
    out = std::move(it->second);
    vars.erase(it);
  }

  static void parse_id_name_array(std::unordered_map<std::string, std::string> &vars, const std::string &name, std::vector<config::id_name_t> &out, std::vector<std::string> *names_out = nullptr, bool treat_strings_as_ids = false) {
    std::string raw;
    erase_take(vars, name, raw);
    // Always reset outputs before parsing to avoid stale/accumulated state
    if (names_out) {
      names_out->clear();
    }
    if (raw.empty()) {
      // No value present in config; leave 'out' as-is to allow caller to
      // decide whether to preserve prior state or reset to defaults.
      return;
    }
    try {
      auto j = nlohmann::json::parse(raw);
      if (j.is_array()) {
        out.clear();
        for (auto &el : j) {
          if (el.is_object()) {
            config::id_name_t v;
            v.id = el.value("id", std::string());
            v.name = el.value("name", std::string());
            if (!v.id.empty() || !v.name.empty()) {
              out.emplace_back(v);
              if (names_out) {
                names_out->push_back(treat_strings_as_ids ? v.id : v.name);
              }
            }
          } else if (el.is_string()) {
            const std::string s = el.get<std::string>();
            if (s.empty()) {
              continue;
            }
            config::id_name_t v;
            if (treat_strings_as_ids) {
              v.id = s;
              v.name = std::string();
            } else {
              v.name = s;
              v.id = std::string();
            }
            out.emplace_back(std::move(v));
            if (names_out) {
              names_out->push_back(treat_strings_as_ids ? s : s);
            }
          }
        }
        return;
      }
    } catch (...) {
      // not JSON, try CSV below
    }
    // CSV fallback
    out.clear();
    std::vector<std::string> tmp;
    {
      std::string item;
      std::stringstream ss(raw);
      while (std::getline(ss, item, ',')) {
        item.erase(item.begin(), std::find_if(item.begin(), item.end(), [](unsigned char ch) {
                     return !std::isspace(ch);
                   }));
        item.erase(std::find_if(item.rbegin(), item.rend(), [](unsigned char ch) {
                     return !std::isspace(ch);
                   }).base(),
                   item.end());
        if (!item.empty()) {
          tmp.push_back(item);
        }
      }
    }
    for (auto &s : tmp) {
      config::id_name_t v;
      if (treat_strings_as_ids) {
        v.id = s;
      } else {
        v.name = s;
      }
      out.emplace_back(std::move(v));
      if (names_out) {
        names_out->push_back(s);
      }
    }
  }

  void apply_heroic(std::unordered_map<std::string, std::string> &vars) {
    // Reset to defaults first so removed keys revert to default values
    heroic = heroic_t {};

    // booleans
    std::string tmp;
    tmp.clear();
    erase_take(vars, "heroic_auto_sync", tmp);
    if (!tmp.empty()) {
      heroic.auto_sync = to_bool(tmp);
    }
    tmp.clear();
    erase_take(vars, "heroic_autosync_remove_uninstalled", tmp);
    if (!tmp.empty()) {
      heroic.autosync_remove_uninstalled = to_bool(tmp);
    }

    // integers
    tmp.clear();
    erase_take(vars, "heroic_recent_games", tmp);
    if (!tmp.empty()) {
      try {
        heroic.recent_games = std::stoi(tmp);
      } catch (...) {
        BOOST_LOG(warning) << "config: invalid heroic_recent_games value: " << tmp;
      }
    }
    // Recent max age (days): optional time-based filter for 'recent' selection
    tmp.clear();
    erase_take(vars, "heroic_recent_max_age_days", tmp);
    if (!tmp.empty()) {
      try {
        heroic.recent_max_age_days = std::max(0, std::stoi(tmp));
      } catch (...) {
        BOOST_LOG(warning) << "config: invalid heroic_recent_max_age_days value: " << tmp;
      }
    }
    // New: delete-after for unplayed auto-synced apps (days)
    tmp.clear();
    erase_take(vars, "heroic_autosync_delete_after_days", tmp);
    if (!tmp.empty()) {
      try {
        heroic.autosync_delete_after_days = std::max(0, std::stoi(tmp));
      } catch (...) {
        BOOST_LOG(warning) << "config: invalid heroic_autosync_delete_after_days value: " << tmp;
      }
    }

    // lists (already cleared by reset above, but explicit for clarity)
    heroic.sync_sources_meta.clear();
    heroic.sync_sources.clear();
    heroic.exclude_games_meta.clear();
    heroic.exclude_games.clear();

    // Sources: accept JSON array of {id,name} or strings (ids). Maintain runtime ids list.
    parse_id_name_array(vars, "heroic_sync_sources", heroic.sync_sources_meta, &heroic.sync_sources, /*treat_strings_as_ids=*/true);
    // Exclusions: accept JSON array of {id,name} or strings (ids). Maintain runtime ids list.
    parse_id_name_array(vars, "heroic_exclude_games", heroic.exclude_games_meta, &heroic.exclude_games, /*treat_strings_as_ids=*/true);
  }
}  // namespace config
