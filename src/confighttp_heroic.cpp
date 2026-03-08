/**
 * @file src/confighttp_heroic.cpp
 * @brief Heroic Games Launcher HTTP endpoints (Linux-only).
 */

#ifdef __linux__

  // standard includes
  #include <chrono>
  #include <ctime>
  #include <filesystem>
  #include <sstream>
  #include <string>

  // third-party includes
  #include <nlohmann/json.hpp>
  #include <Simple-Web-Server/server_https.hpp>

  // local includes
  #include "config_heroic.h"
  #include "confighttp.h"
  #include "logging.h"
  #include "src/platform/linux/heroic_integration.h"
  #include "src/platform/linux/heroic_library.h"

namespace confighttp {

  using resp_https_t = std::shared_ptr<typename SimpleWeb::ServerBase<SimpleWeb::HTTPS>::Response>;
  using req_https_t = std::shared_ptr<typename SimpleWeb::ServerBase<SimpleWeb::HTTPS>::Request>;

  // Forward declarations for helpers defined in confighttp.cpp
  bool authenticate(resp_https_t response, req_https_t request);
  void print_req(const req_https_t &request);
  void send_response(resp_https_t response, const nlohmann::json &output_tree);
  void bad_request(resp_https_t response, req_https_t request, const std::string &error_message = "Bad Request");

  static std::string get_heroic_config_dir() {
    const char *home = std::getenv("HOME");
    if (home) {
      return std::string(home) + "/.config/heroic";
    }
    return "";
  }

  static bool is_heroic_installed() {
    auto config_dir = get_heroic_config_dir();
    if (config_dir.empty()) {
      return false;
    }
    return std::filesystem::exists(config_dir);
  }

  static std::string source_to_string(platf::heroic::Source source) {
    switch (source) {
      case platf::heroic::Source::EPIC:
        return "epic";
      case platf::heroic::Source::GOG:
        return "gog";
      case platf::heroic::Source::AMAZON:
        return "amazon";
      case platf::heroic::Source::SIDELOAD:
        return "sideload";
      default:
        return "unknown";
    }
  }

  void getHeroicStatus(resp_https_t response, req_https_t request) {
    if (!authenticate(response, request)) {
      return;
    }
    print_req(request);

    nlohmann::json out;
    out["installed"] = is_heroic_installed();
    out["auto_sync_enabled"] = config::heroic.auto_sync;

    auto config_dir = get_heroic_config_dir();
    if (!config_dir.empty() && std::filesystem::exists(config_dir)) {
      try {
        auto games = platf::heroic::get_all_games(config_dir);
        out["game_count"] = games.size();
      } catch (...) {
        out["game_count"] = 0;
      }
    } else {
      out["game_count"] = 0;
    }

    auto *instance = platf::heroic::get_instance();
    out["integration_running"] = (instance != nullptr);

    BOOST_LOG(debug) << "Heroic status: installed=" << out["installed"]
                     << ", game_count=" << out["game_count"]
                     << ", auto_sync_enabled=" << out["auto_sync_enabled"]
                     << ", integration_running=" << out["integration_running"];

    send_response(response, out);
  }

  void getHeroicGames(resp_https_t response, req_https_t request) {
    if (!authenticate(response, request)) {
      return;
    }
    print_req(request);

    nlohmann::json out;
    nlohmann::json games_array = nlohmann::json::array();

    if (!is_heroic_installed()) {
      out["games"] = games_array;
      send_response(response, out);
      return;
    }

    try {
      auto config_dir = get_heroic_config_dir();
      auto games = platf::heroic::get_all_games(config_dir);

      for (const auto &game : games) {
        nlohmann::json game_json;
        game_json["app_name"] = game.app_name;
        game_json["title"] = game.title;
        game_json["source"] = source_to_string(game.runner);
        game_json["is_installed"] = game.is_installed;
        game_json["platform"] = game.platform;
        games_array.push_back(std::move(game_json));
      }

      BOOST_LOG(debug) << "Heroic games: returned " << games_array.size() << " games";
    } catch (const std::exception &e) {
      BOOST_LOG(warning) << "Heroic games: failed to load games: " << e.what();
    }

    out["games"] = std::move(games_array);
    send_response(response, out);
  }

  void postHeroicForceSync(resp_https_t response, req_https_t request) {
    if (!authenticate(response, request)) {
      return;
    }
    print_req(request);

    nlohmann::json out;

    auto *instance = platf::heroic::get_instance();
    if (!instance) {
      out["success"] = false;
      out["message"] = "Heroic integration not running";
      send_response(response, out);
      return;
    }

    try {
      bool result = instance->force_sync();
      out["success"] = result;
      out["message"] = result ? "Sync completed successfully" : "Sync failed";
      BOOST_LOG(info) << "Heroic force sync: " << (result ? "success" : "failed");
    } catch (const std::exception &e) {
      out["success"] = false;
      out["message"] = std::string("Sync failed: ") + e.what();
      BOOST_LOG(warning) << "Heroic force sync failed: " << e.what();
    }

    send_response(response, out);
  }

}  // namespace confighttp

#endif  // __linux__
