/**
 * @file src/platform/linux/heroic_integration.h
 * @brief Integration manager for Heroic Games Launcher.
 *
 * Coordinates synchronization between Heroic's game library and Sunshine's apps.json.
 * Manages file watching, automatic sync, and manual sync operations.
 */
#pragma once

#ifdef __linux__

  #include "src/platform/common.h"

  #include <functional>
  #include <memory>

namespace platf::heroic {

  /**
   * @brief Integration manager for Heroic Games Launcher.
   *
   * This class coordinates all Heroic-related sync operations:
   * - File watching for library changes
   * - Automatic synchronization when library changes
   * - Manual sync triggers
   * - Initial sync on startup (if configured)
   *
   * Uses PIMPL pattern to hide implementation details including
   * the file watcher and internal state.
   *
   * Usage:
   * @code
   *   HeroicIntegration integration;
   *   integration.start();  // Starts watcher, optionally runs initial sync
   *   // ... later ...
   *   integration.force_sync();  // Manual sync
   *   // ... on shutdown ...
   *   integration.stop();
   * @endcode
   */
  class HeroicIntegration {
  public:
    /**
     * @brief Construct a new Heroic Integration manager.
     */
    HeroicIntegration();

    /**
     * @brief Destructor - stops watching and cleans up resources.
     */
    ~HeroicIntegration();

    // Non-copyable, non-movable (owns background resources)
    HeroicIntegration(const HeroicIntegration &) = delete;
    HeroicIntegration &operator=(const HeroicIntegration &) = delete;
    HeroicIntegration(HeroicIntegration &&) = delete;
    HeroicIntegration &operator=(HeroicIntegration &&) = delete;

    /**
     * @brief Start the integration.
     *
     * If auto_sync is enabled in config, runs an initial sync.
     * Starts the file watcher to monitor Heroic library changes.
     */
    void start();

    /**
     * @brief Stop the integration.
     *
     * Stops the file watcher and cleans up resources.
     * Idempotent: safe to call if not running.
     */
    void stop();

    /**
     * @brief Run full sync from Heroic library to apps.json.
     *
     * Performs the complete sync operation:
     * 1. Load games from all configured Heroic sources
     * 2. Filter games based on configuration
     * 3. Read current apps.json
     * 4. Apply metadata to matching apps
     * 5. Mark new apps as Heroic-managed
     * 6. Purge expired/uninstalled apps
     * 7. Write updated apps.json
     * 8. Refresh HTTP cache
     *
     * @return true on success, false on error
     */
    bool sync_apps_metadata();

    /**
     * @brief Force a manual sync (bypasses debouncing).
     *
     * Directly calls sync_apps_metadata() without any debouncing.
     * Use this for user-initiated sync operations.
     *
     * @return true on success, false on error
     */
    bool force_sync();

    /**
     * @brief Handle library change from file watcher.
     *
     * Called by the file watcher when changes are detected.
     * Implements debouncing to prevent rapid re-syncs.
     */
    void handle_library_change();

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
  };

  /**
   * @brief Start the Heroic integration (factory function).
   *
   * Creates and starts the Heroic integration manager.
   * Returns a deinit_t pointer for lifecycle management.
   *
   * @return std::unique_ptr<platf::deinit_t> Managed integration instance
   */
  std::unique_ptr<platf::deinit_t> start();

  /**
   * @brief Get the global HeroicIntegration instance (may be null if not started).
   */
  HeroicIntegration *get_instance();

}  // namespace platf::heroic

#endif  // __linux__
