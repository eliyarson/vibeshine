/**
 * @file src/platform/linux/heroic_integration.cpp
 * @brief Integration manager for Heroic Games Launcher.
 */

#ifdef __linux__

  #include "heroic_integration.h"

  #include "src/config.h"
  #include "src/config_heroic.h"
  #include "src/confighttp.h"
  #include "src/file_handler.h"
  #include "src/logging.h"
  #include "src/platform/linux/heroic_library.h"
  #include "src/platform/linux/heroic_sync.h"
  #include "src/platform/linux/heroic_watcher.h"

  #include <atomic>
  #include <chrono>
  #include <filesystem>
  #include <mutex>
  #include <nlohmann/json.hpp>
  #include <string>
  #include <thread>
  #include <unordered_set>

namespace platf::heroic {

  // Global instance pointer for deinit_t lifecycle management
  static std::atomic<HeroicIntegration *> g_instance {nullptr};

  /**
   * @brief Get the global HeroicIntegration instance (may be null if not started).
   */
  HeroicIntegration *get_instance() {
    return g_instance.load(std::memory_order_acquire);
  }

  /**
   * @brief Expand ~ in path to home directory.
   */
  static std::string expand_home(const std::string &path) {
    if (!path.empty() && path[0] == '~') {
      const char *home = std::getenv("HOME");
      if (home) {
        return std::string(home) + path.substr(1);
      }
    }
    return path;
  }

  /**
   * @brief Get default Heroic config directory.
   */
  static std::string get_default_heroic_config_dir() {
    return expand_home("~/.config/heroic");
  }

  /**
   * @brief Convert Source enum to string for marking apps.
   */
  static std::string source_to_string(Source source) {
    switch (source) {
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

  /**
   * @brief Implementation class for HeroicIntegration (PIMPL pattern).
   */
  class HeroicIntegration::Impl {
  public:
    Impl():
        heroic_config_dir_(get_default_heroic_config_dir()),
        apps_path_((platf::appdata() / "apps.json").string()),
        running_(false),
        sync_pending_(false) {}

    ~Impl() {
      stop();
    }

    void start() {
      std::lock_guard<std::mutex> lock(mutex_);

      if (running_) {
        return;  // Already running
      }

      BOOST_LOG(info) << "Heroic integration: starting";

      // Run initial sync if auto_sync is enabled
      if (config::heroic.auto_sync) {
        BOOST_LOG(debug) << "Heroic integration: running initial sync";
        sync_apps_metadata_unlocked();
      }

      // Start file watcher
      watcher_.set_callback([this]() {
        handle_library_change();
      });
      watcher_.start();

      running_ = true;
      BOOST_LOG(info) << "Heroic integration: started";
    }

    void stop() {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_) {
          return;
        }
        stop_flag_ = true;
        running_ = false;
      }
      if (pending_thread_.joinable()) {
        pending_thread_.join();
      }
      watcher_.stop();
      BOOST_LOG(info) << "Heroic integration: stopped";
    }

    bool sync_apps_metadata() {
      std::lock_guard<std::mutex> lock(mutex_);
      return sync_apps_metadata_unlocked();
    }

    bool force_sync() {
      return sync_apps_metadata();
    }

    void handle_library_change() {
      std::lock_guard<std::mutex> lock(mutex_);

      if (!running_ || sync_pending_) {
        return;
      }

      sync_pending_ = true;

      if (pending_thread_.joinable()) {
        pending_thread_.detach();
      }

      pending_thread_ = std::thread([this]() {
        if (!stop_flag_) {
          BOOST_LOG(info) << "Heroic integration: handling library change";
          sync_apps_metadata();
        }
        {
          std::lock_guard<std::mutex> lock(mutex_);
          sync_pending_ = false;
        }
      });
    }

  private:
    /**
     * @brief Internal sync implementation (must be called with mutex held).
     */
    bool sync_apps_metadata_unlocked() {
      using json = nlohmann::json;

      BOOST_LOG(debug) << "Heroic integration: starting sync";

      try {
        // Step 1: Load games from all configured sources
        auto all_games = get_all_games(heroic_config_dir_, config::heroic.sync_sources);
        BOOST_LOG(debug) << "Heroic integration: loaded " << all_games.size() << " games from library";

        // Step 2: Filter games based on configuration
        auto selected_games = sync::select_games_for_sync(all_games, config::heroic);
        BOOST_LOG(debug) << "Heroic integration: selected " << selected_games.size() << " games for sync";

        // Build set of selected game IDs for purge logic
        std::unordered_set<std::string> selected_ids;
        for (const auto &game : selected_games) {
          selected_ids.insert(game.app_name);
        }

        // Build set of uninstalled game IDs
        std::unordered_set<std::string> uninstalled_ids;
        for (const auto &game : all_games) {
          if (!game.is_installed) {
            uninstalled_ids.insert(game.app_name);
          }
        }

        // Step 3: Read apps.json
        std::string content = file_handler::read_file(apps_path_.c_str());
        if (content.empty()) {
          BOOST_LOG(error) << "Heroic integration: failed to read apps.json";
          return false;
        }

        json root;
        try {
          root = json::parse(content);
        } catch (const json::parse_error &e) {
          BOOST_LOG(error) << "Heroic integration: failed to parse apps.json: " << e.what();
          return false;
        }

        if (!root.contains("apps") || !root["apps"].is_array()) {
          BOOST_LOG(error) << "Heroic integration: apps.json has no 'apps' array";
          return false;
        }

        // Step 4: Apply metadata to apps
        auto &apps = root["apps"];
        std::size_t matched = 0;

        // Build lookup map of existing apps by heroic-id
        std::unordered_map<std::string, std::size_t> app_by_heroic_id;
        for (std::size_t i = 0; i < apps.size(); ++i) {
          auto &app = apps[i];
          if (app.contains("heroic-id") && app["heroic-id"].is_string()) {
            app_by_heroic_id[app["heroic-id"].get<std::string>()] = i;
          }
        }

        // Track which games we processed
        std::unordered_set<std::string> processed_ids;

        for (const auto &game : selected_games) {
          auto it = app_by_heroic_id.find(game.app_name);
          json *app_ptr = nullptr;

          if (it != app_by_heroic_id.end()) {
            // Found existing app
            app_ptr = &apps[it->second];
          } else {
            // Create new app entry
            json new_app = json::object();
            new_app["name"] = game.title;
            apps.push_back(new_app);
            app_ptr = &apps.back();
          }

          json &app = *app_ptr;

          // Apply metadata
          sync::apply_metadata_to_app(game, app);

          // Mark as Heroic-managed
          std::string source_str = source_to_string(game.runner);
          sync::mark_app_as_heroic_auto(app, source_str);

          // Add timestamp
          app["heroic-synced-at"] = sync::now_iso8601_utc();

          processed_ids.insert(game.app_name);
          matched++;
        }

        BOOST_LOG(debug) << "Heroic integration: matched " << matched << " apps";

        // Step 5: Purge expired/uninstalled apps
        bool purged = sync::purge_heroic_apps(
          root,
          uninstalled_ids,
          config::heroic.autosync_delete_after_days,
          config::heroic.autosync_remove_uninstalled,
          selected_ids
        );

        if (purged) {
          BOOST_LOG(debug) << "Heroic integration: purged expired/uninstalled apps";
        }

        // Step 6: Write apps.json back
        std::string new_content = root.dump(2);
        if (file_handler::write_file(apps_path_.c_str(), new_content) != 0) {
          BOOST_LOG(error) << "Heroic integration: failed to write apps.json";
          return false;
        }

        BOOST_LOG(info) << "Heroic integration: sync completed, matched=" << matched;

        // Step 7: Refresh HTTP cache
        try {
          confighttp::refresh_client_apps_cache(root);
        } catch (const std::exception &e) {
          BOOST_LOG(warning) << "Heroic integration: failed to refresh HTTP cache: " << e.what();
        }

        return true;
      } catch (const std::exception &e) {
        BOOST_LOG(error) << "Heroic integration: sync failed: " << e.what();
        return false;
      } catch (...) {
        BOOST_LOG(error) << "Heroic integration: sync failed: unknown error";
        return false;
      }
    }

    HeroicWatcher watcher_;
    std::string heroic_config_dir_;
    std::string apps_path_;
    bool running_;
    bool sync_pending_;
    std::mutex mutex_;
    std::thread pending_thread_;
    std::atomic<bool> stop_flag_ {false};
  };

  // HeroicIntegration public methods

  HeroicIntegration::HeroicIntegration():
      impl_(std::make_unique<Impl>()) {}

  HeroicIntegration::~HeroicIntegration() {
    stop();
  }

  void HeroicIntegration::start() {
    impl_->start();
  }

  void HeroicIntegration::stop() {
    impl_->stop();
  }

  bool HeroicIntegration::sync_apps_metadata() {
    return impl_->sync_apps_metadata();
  }

  bool HeroicIntegration::force_sync() {
    return impl_->force_sync();
  }

  void HeroicIntegration::handle_library_change() {
    impl_->handle_library_change();
  }

  // deinit_t wrapper for lifecycle management

  class deinit_impl_t: public platf::deinit_t {
  public:
    deinit_impl_t() {
      BOOST_LOG(info) << "Heroic integration: initialized";
      g_instance.store(&integration_, std::memory_order_release);
      integration_.start();
    }

    ~deinit_impl_t() override {
      integration_.stop();
      g_instance.store(nullptr, std::memory_order_release);
      BOOST_LOG(info) << "Heroic integration: deinitialized";
    }

  private:
    HeroicIntegration integration_;
  };

  std::unique_ptr<platf::deinit_t> start() {
    return std::make_unique<deinit_impl_t>();
  }

}  // namespace platf::heroic

#endif  // __linux__
