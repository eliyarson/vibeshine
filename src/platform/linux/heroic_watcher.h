/**
 * @file src/platform/linux/heroic_watcher.h
 * @brief File watcher for Heroic Games Launcher library changes using inotify.
 *
 * Monitors Heroic configuration directories for library changes and notifies
 * via callback when changes are detected. Uses debouncing to prevent rapid
 * re-syncs when Heroic writes multiple files.
 */
#pragma once

// standard includes
#include <functional>
#include <string>
#include <vector>

namespace platf::heroic {

  /**
   * @brief Callback type for library change notifications.
   */
  using ChangeCallback = std::function<void()>;

  /**
   * @brief File watcher for Heroic Games Launcher library directories.
   *
   * Uses Linux inotify to efficiently monitor Heroic's configuration directories
   * for changes to game libraries. When changes are detected, the registered
   * callback is invoked after a debounce period to prevent rapid re-syncs.
   *
   * Default watch paths:
   * - ~/.config/heroic/store_cache/ (Epic, GOG, Amazon libraries)
   * - ~/.config/heroic/sideload_apps/ (sideloaded games)
   *
   * Thread-safe: The watcher runs in a separate thread and properly handles
   * cleanup on destruction.
   *
   * Usage:
   * @code
   *   HeroicWatcher watcher;
   *   watcher.set_callback([]() {
   *     // Re-sync Heroic library
   *   });
   *   watcher.start();
   *   // ... later ...
   *   watcher.stop();
   * @endcode
   */
  class HeroicWatcher {
  public:
    /**
     * @brief Construct a new Heroic Watcher with default paths.
     */
    HeroicWatcher();

    /**
     * @brief Destructor - stops watching and cleans up resources.
     */
    ~HeroicWatcher();

    // Non-copyable, non-movable (owns thread and file descriptors)
    HeroicWatcher(const HeroicWatcher &) = delete;
    HeroicWatcher &operator=(const HeroicWatcher &) = delete;
    HeroicWatcher(HeroicWatcher &&) = delete;
    HeroicWatcher &operator=(HeroicWatcher &&) = delete;

    /**
     * @brief Set the callback to be invoked when library changes are detected.
     *
     * @param cb Callback function to invoke on changes.
     */
    void set_callback(ChangeCallback cb);

    /**
     * @brief Set custom watch paths (replaces default paths).
     *
     * Must be called before start(). Paths should be absolute or use ~ for home.
     *
     * @param paths List of directory paths to watch.
     */
    void set_watch_paths(const std::vector<std::string> &paths);

    /**
     * @brief Start watching for changes.
     *
     * Spawns a background thread to monitor directories.
     * Idempotent: safe to call if already watching.
     */
    void start();

    /**
     * @brief Stop watching for changes.
     *
     * Stops the background thread and cleans up inotify resources.
     * Idempotent: safe to call if not watching.
     */
    void stop();

    /**
     * @brief Check if the watcher is currently active.
     *
     * @return true if watching, false otherwise.
     */
    bool is_watching() const;

  private:
    /**
     * @brief Initialize inotify and add watches for all paths.
     *
     * @return true on success, false on failure.
     */
    bool init_inotify();

    /**
     * @brief Add inotify watch for a single path.
     *
     * @param path Directory path to watch.
     * @return Watch descriptor on success, -1 on failure.
     */
    int add_watch(const std::string &path);

    /**
     * @brief Main watcher loop (runs in separate thread).
     */
    void watch_loop();

    /**
     * @brief Expand ~ in path to home directory.
     *
     * @param path Path possibly containing ~.
     * @return Expanded path.
     */
    static std::string expand_home(const std::string &path);

    /**
     * @brief Get default watch paths.
     *
     * @return Vector of default paths to watch.
     */
    static std::vector<std::string> get_default_paths();

    struct Impl;
    Impl *pimpl;
  };

}  // namespace platf::heroic
