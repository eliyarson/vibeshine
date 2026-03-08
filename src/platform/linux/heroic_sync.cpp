/**
 * @file src/platform/linux/heroic_sync.cpp
 * @brief Sync selection logic for Heroic Games Launcher integration.
 */

#include "src/platform/linux/heroic_sync.h"

#include "src/logging.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>

namespace platf::heroic::sync {

  /**
   * @brief Convert string to lowercase for case-insensitive comparison.
   *
   * @param s Input string
   * @return Lowercase copy of the string
   */
  static std::string
    to_lower_copy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    return s;
  }

  /**
   * @brief Convert Source enum to string.
   *
   * @param s Source enum value
   * @return String representation (epic, gog, amazon, sideload, unknown)
   */
  static std::string source_to_string(Source s) {
    switch (s) {
      case Source::EPIC:
        return "epic";
      case Source::GOG:
        return "gog";
      case Source::AMAZON:
        return "amazon";
      case Source::SIDELOAD:
        return "sideload";
      default:
        return "unknown";
    }
  }

  std::unordered_set<std::string>
    build_exclusion_set(const std::vector<std::string> &ids) {
    std::unordered_set<std::string> result;
    result.reserve(ids.size());
    for (const auto &id : ids) {
      auto lowered = to_lower_copy(id);
      if (!lowered.empty()) {
        result.insert(std::move(lowered));
      }
    }
    return result;
  }

  bool
    is_game_excluded(const Game &game, const std::unordered_set<std::string> &exclude_set) {
    if (exclude_set.empty()) {
      return false;
    }
    // Check both app_name and uuid for exclusion
    auto app_name_lower = to_lower_copy(game.app_name);
    if (!app_name_lower.empty() && exclude_set.count(app_name_lower)) {
      return true;
    }
    auto uuid_lower = to_lower_copy(game.uuid);
    if (!uuid_lower.empty() && exclude_set.count(uuid_lower)) {
      return true;
    }
    return false;
  }

  std::vector<Game>
    select_games_for_sync(const std::vector<Game> &games, const config::heroic_t &config) {
    std::vector<Game> result;

    // Step 1: Build exclusion set from config
    auto exclude_set = build_exclusion_set(config.exclude_games);

    // Step 2: Filter games
    std::vector<Game> candidates;
    candidates.reserve(games.size());

    for (const auto &game : games) {
      // Skip excluded games
      if (is_game_excluded(game, exclude_set)) {
        continue;
      }

      // Skip uninstalled games if autosync_remove_uninstalled is enabled
      if (config.autosync_remove_uninstalled && !game.is_installed) {
        continue;
      }

      candidates.push_back(game);
    }

    // Step 3: Apply recent_games limit if configured
    if (config.recent_games > 0 && static_cast<int>(candidates.size()) > config.recent_games) {
      // Note: The Game struct doesn't have last_played field currently.
      // For now, we take the first N games. Future enhancement could add
      // last_played tracking and sort by recency.
      //
      // TODO: When last_played is added to Game struct:
      // std::sort(candidates.begin(), candidates.end(), [](const Game &a, const Game &b) {
      //   return a.last_played > b.last_played;
      // });

      candidates.resize(config.recent_games);
    }

    result = std::move(candidates);

    // Log selection summary
    BOOST_LOG(debug) << "Selected " << result.size() << "/" << games.size() << " games for sync";

    return result;
  }

  void
    apply_metadata_to_app(const Game &game, nlohmann::json &app) {
    try {
      if (!game.title.empty()) {
        app["name"] = game.title;
      }
    } catch (...) {}

    try {
      app["heroic-id"] = game.app_name;
    } catch (...) {}

    try {
      app["heroic-source"] = source_to_string(game.runner);
    } catch (...) {}

    try {
      if (!game.uuid.empty()) {
        app["heroic-uuid"] = game.uuid;
      }
    } catch (...) {}

    try {
      if (!game.art_cover.empty()) {
        auto dstDir = platf::appdata() / "covers";
        file_handler::make_directory(dstDir.string());

        std::string filename = "heroic_" + game.app_name + ".png";
        auto dst = dstDir / filename;
        bool copy_ok = std::filesystem::copy_file(game.art_cover, dst, std::filesystem::copy_options::overwrite_existing);
        if (copy_ok) {
          app["image-path"] = dst.generic_string();
        }
      }
    } catch (...) {}

    try {
      if (app.contains("cmd")) {
        app.erase("cmd");
      }
      if (app.contains("working-dir")) {
        app.erase("working-dir");
      }
    } catch (...) {}
  }

  void
    mark_app_as_heroic_auto(nlohmann::json &app, const std::string &source) {
    try {
      app["heroic-managed"] = "auto";
      app["heroic-source"] = source;
    } catch (...) {}
  }

  LaunchCommand
    build_launch_command(const Game &game, const GamesConfig &game_config, const std::string &heroic_exe) {
    LaunchCommand result;

    result.working_dir = game.install_path;

    // Collect environment variables
    std::vector<std::string> env_vars;

    // Windows games require Wine/Proton configuration
    if (game.platform == "windows") {
      // Set WINEPREFIX if configured
      if (!game_config.wine_prefix.empty()) {
        env_vars.push_back("WINEPREFIX=" + game_config.wine_prefix);
      }

      // Add esync/fsync environment variables
      if (game_config.enable_esync) {
        env_vars.push_back("WINEESYNC=1");
      }
      if (game_config.enable_fsync) {
        env_vars.push_back("WINEFSYNC=1");
      }

      // Add user-configured environment options
      for (const auto &env_opt : game_config.env_options) {
        if (!env_opt.empty()) {
          env_vars.push_back(env_opt);
        }
      }

      // Build the command
      std::string cmd;

      // Add wrapper options (e.g., gamemoderun, mangohud)
      for (const auto &wrapper : game_config.wrapper_options) {
        if (!wrapper.empty()) {
          cmd += wrapper + " ";
        }
      }

      // For Heroic launch, use the heroic:// protocol with the executable
      // This delegates to Heroic's built-in launch handling which resolves wine paths
      if (!heroic_exe.empty()) {
        cmd += heroic_exe + " heroic://launch/" + game.app_name;
      } else {
        // Fallback: direct wine execution if no heroic executable provided
        std::string wine_exe = "wine";
        if (!game_config.wine_version.empty()) {
          // wine_version typically contains the path or name
          wine_exe = game_config.wine_version;
        }
        cmd += wine_exe + " " + game.executable;
      }

      result.cmd = cmd;
    } else {
      // Linux games: launch directly through Heroic
      std::string cmd;

      // Add wrapper options
      for (const auto &wrapper : game_config.wrapper_options) {
        if (!wrapper.empty()) {
          cmd += wrapper + " ";
        }
      }

      // Add user-configured environment options for native games too
      for (const auto &env_opt : game_config.env_options) {
        if (!env_opt.empty()) {
          env_vars.push_back(env_opt);
        }
      }

      // Use Heroic to launch the game
      if (!heroic_exe.empty()) {
        cmd += heroic_exe + " heroic://launch/" + game.app_name;
      } else if (!game.executable.empty()) {
        // Fallback: direct execution
        cmd += game.executable;
      }

      result.cmd = cmd;
    }

    result.env = std::move(env_vars);

    BOOST_LOG(debug) << "Built launch command for " << game.title << ": " << result.cmd;

    return result;
  }

  /**
   * @brief Get current time as ISO8601 UTC string.
   */
  std::string now_iso8601_utc() {
    std::time_t now = std::time(nullptr);
    std::tm *tm_info = std::gmtime(&now);
    if (!tm_info) {
      return "";
    }
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", tm_info);
    return std::string(buf);
  }

  /**
   * @brief Parse ISO8601 UTC string to time_t.
   */
  bool parse_iso8601_utc(const std::string &s, std::time_t &out) {
    if (s.empty()) {
      return false;
    }
    int Y = 0, M = 0, D = 0, h = 0, m = 0, sec = 0, sg = 0, oh = 0, om = 0;
    size_t pos = 0;
    auto rd = [&](int &d, size_t n) {
      if (pos + n > s.size()) {
        return false;
      }
      int v = 0;
      for (size_t i = 0; i < n; ++i) {
        char c = s[pos + i];
        if (c < '0' || c > '9') {
          return false;
        }
        v = v * 10 + (c - '0');
      }
      pos += n;
      d = v;
      return true;
    };
    if (!rd(Y, 4) || pos >= s.size() || s[pos++] != '-' || !rd(M, 2) || pos >= s.size() || s[pos++] != '-' || !rd(D, 2) || pos >= s.size()) {
      return false;
    }
    if (!(s[pos] == 'T' || s[pos] == 't' || s[pos] == ' ')) {
      return false;
    }
    ++pos;
    if (!rd(h, 2) || pos >= s.size() || s[pos++] != ':' || !rd(m, 2) || pos >= s.size() || s[pos++] != ':' || !rd(sec, 2)) {
      return false;
    }
    if (pos < s.size() && s[pos] == '.') {
      ++pos;
      while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
        ++pos;
      }
    }
    if (pos < s.size()) {
      char c = s[pos];
      if (c == 'Z' || c == 'z') {
        ++pos;
      } else if (c == '+' || c == '-') {
        sg = (c == '+') ? 1 : -1;
        ++pos;
        if (!rd(oh, 2) || pos >= s.size() || s[pos++] != ':' || !rd(om, 2)) {
          return false;
        }
      }
    }
    std::tm tm {};
    tm.tm_year = Y - 1900;
    tm.tm_mon = M - 1;
    tm.tm_mday = D;
    tm.tm_hour = h;
    tm.tm_min = m;
    tm.tm_sec = sec;
    std::time_t t = timegm(&tm);
    if (t == (std::time_t) -1) {
      return false;
    }
    if (sg) {
      t -= (oh * 3600L + om * 60L) * sg;
    }
    out = t;
    return true;
  }

  /**
   * @brief Check if an app should be deleted based on TTL.
   */
  bool should_ttl_delete(const nlohmann::json &app, int delete_after_days, std::time_t now_time) {
    if (delete_after_days <= 0) {
      return false;
    }
    std::string hid;
    try {
      if (app.contains("heroic-id")) {
        hid = app["heroic-id"].get<std::string>();
      }
    } catch (...) {}
    std::time_t added = 0;
    bool has = false;
    try {
      if (app.contains("heroic-added-at")) {
        has = parse_iso8601_utc(app["heroic-added-at"].get<std::string>(), added);
      }
    } catch (...) {}
    if (!has) {
      added = now_time;
    }
    std::time_t deadline = added + static_cast<long long>(delete_after_days) * 86400LL;
    return now_time >= deadline;
  }

  /**
   * @brief Purge Heroic apps that are expired or uninstalled.
   */
  bool purge_heroic_apps(nlohmann::json &root, const std::unordered_set<std::string> &uninstalled_ids, int delete_after_days, bool remove_uninstalled, const std::unordered_set<std::string> &selected_ids) {
    nlohmann::json kept = nlohmann::json::array();
    bool changed = false;

    for (auto &app : root["apps"]) {
      bool is_auto = false;
      std::string hid;
      try {
        is_auto = app.contains("heroic-managed") && app["heroic-managed"].get<std::string>() == "auto";
        if (app.contains("heroic-id")) {
          hid = app["heroic-id"].get<std::string>();
        }
      } catch (...) {}

      if (is_auto && !hid.empty()) {
        if (remove_uninstalled && uninstalled_ids.contains(hid)) {
          changed = true;
          continue;
        }

        if (should_ttl_delete(app, delete_after_days, std::time(nullptr))) {
          changed = true;
          continue;
        }

        if (selected_ids.contains(hid)) {
          kept.push_back(app);
          continue;
        }
      }

      kept.push_back(app);
    }

    if (kept.size() != root["apps"].size()) {
      root["apps"] = std::move(kept);
    }

    return changed;
  }

}  // namespace platf::heroic::sync
