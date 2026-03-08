/**
 * @file src/platform/linux/heroic_watcher.cpp
 * @brief Implementation of Heroic library file watcher using inotify.
 */

// standard includes
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <sys/inotify.h>
#include <thread>
#include <unistd.h>
#include <vector>

// local includes
#include "src/platform/linux/heroic_watcher.h"

namespace platf::heroic {

  // inotify event mask for watching file changes
  constexpr uint32_t WATCH_MASK = IN_CREATE | IN_DELETE | IN_MODIFY | IN_MOVED_FROM | IN_MOVED_TO;

  // Debounce delay in milliseconds
  constexpr auto DEBOUNCE_DELAY = std::chrono::milliseconds(500);

  /**
   * @brief Implementation details for HeroicWatcher.
   *
   * Uses PIMPL pattern to hide implementation details and reduce header dependencies.
   */
  struct HeroicWatcher::Impl {
    int inotify_fd = -1;  ///< inotify file descriptor
    std::vector<int> watch_descriptors;  ///< Watch descriptors for each path
    std::vector<std::string> watch_paths;  ///< Paths being watched
    ChangeCallback callback;  ///< User-provided change callback
    std::thread watch_thread;  ///< Background watcher thread
    std::mutex mutex;  ///< Protects shared state
    std::condition_variable cv;  ///< For thread synchronization
    bool running = false;  ///< Whether watcher is active
    bool stop_requested = false;  ///< Stop signal for thread
    bool pending_callback = false;  ///< Whether a callback is pending debounce
    std::chrono::steady_clock::time_point last_event_time;  ///< Time of last inotify event
  };

  HeroicWatcher::HeroicWatcher():
      pimpl(new Impl()) {
    pimpl->watch_paths = get_default_paths();
  }

  HeroicWatcher::~HeroicWatcher() {
    stop();
    delete pimpl;
  }

  std::vector<std::string> HeroicWatcher::get_default_paths() {
    return {
      expand_home("~/.config/heroic/store_cache/"),
      expand_home("~/.config/heroic/sideload_apps/")
    };
  }

  std::string HeroicWatcher::expand_home(const std::string &path) {
    if (!path.empty() && path[0] == '~') {
      const char *home = std::getenv("HOME");
      if (home) {
        return std::string(home) + path.substr(1);
      }
    }
    return path;
  }

  void HeroicWatcher::set_callback(ChangeCallback cb) {
    std::lock_guard<std::mutex> lock(pimpl->mutex);
    pimpl->callback = std::move(cb);
  }

  void HeroicWatcher::set_watch_paths(const std::vector<std::string> &paths) {
    std::lock_guard<std::mutex> lock(pimpl->mutex);
    if (pimpl->running) {
      return;  // Cannot change paths while running
    }
    pimpl->watch_paths.clear();
    for (const auto &path : paths) {
      pimpl->watch_paths.push_back(expand_home(path));
    }
  }

  bool HeroicWatcher::init_inotify() {
    pimpl->inotify_fd = inotify_init();
    if (pimpl->inotify_fd < 0) {
      return false;
    }

    pimpl->watch_descriptors.clear();
    for (const auto &path : pimpl->watch_paths) {
      int wd = add_watch(path);
      if (wd >= 0) {
        pimpl->watch_descriptors.push_back(wd);
      }
    }

    return !pimpl->watch_descriptors.empty();
  }

  int HeroicWatcher::add_watch(const std::string &path) {
    int wd = inotify_add_watch(pimpl->inotify_fd, path.c_str(), WATCH_MASK);
    return wd;
  }

  void HeroicWatcher::watch_loop() {
    constexpr size_t EVENT_SIZE = sizeof(struct inotify_event);
    constexpr size_t BUF_LEN = 1024 * (EVENT_SIZE + 16);
    char buffer[BUF_LEN];

    while (pimpl->running && !pimpl->stop_requested) {
      // Use select or poll with timeout for debouncing
      fd_set read_fds;
      FD_ZERO(&read_fds);
      FD_SET(pimpl->inotify_fd, &read_fds);

      // Timeout for select - check every 100ms for stop and debounce
      struct timeval tv;
      tv.tv_sec = 0;
      tv.tv_usec = 100000;  // 100ms

      int ret = select(pimpl->inotify_fd + 1, &read_fds, nullptr, nullptr, &tv);

      if (pimpl->stop_requested) {
        break;
      }

      if (ret < 0) {
        // Error or interrupt
        if (errno == EINTR) {
          continue;
        }
        break;
      }

      if (ret > 0 && FD_ISSET(pimpl->inotify_fd, &read_fds)) {
        // Read events
        ssize_t length = read(pimpl->inotify_fd, buffer, BUF_LEN);
        if (length < 0) {
          continue;
        }

        // Process events - we just need to know something changed
        ssize_t i = 0;
        while (i < length) {
          struct inotify_event *event = reinterpret_cast<struct inotify_event *>(&buffer[i]);
          if (event->len > 0 || (event->mask & IN_ISDIR) == 0) {
            // Record the time of this event for debouncing
            std::lock_guard<std::mutex> lock(pimpl->mutex);
            pimpl->last_event_time = std::chrono::steady_clock::now();
            pimpl->pending_callback = true;
          }
          i += EVENT_SIZE + event->len;
        }
      }

      // Check if we should fire the debounced callback
      if (pimpl->pending_callback) {
        std::lock_guard<std::mutex> lock(pimpl->mutex);
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
          now - pimpl->last_event_time
        );

        if (elapsed >= DEBOUNCE_DELAY) {
          pimpl->pending_callback = false;
          if (pimpl->callback) {
            // Fire callback outside of lock to prevent deadlock
            ChangeCallback cb = pimpl->callback;
            pimpl->mutex.unlock();
            cb();
            pimpl->mutex.lock();
          }
        }
      }
    }
  }

  void HeroicWatcher::start() {
    std::lock_guard<std::mutex> lock(pimpl->mutex);

    if (pimpl->running) {
      return;  // Already running
    }

    if (!init_inotify()) {
      return;
    }

    pimpl->running = true;
    pimpl->stop_requested = false;
    pimpl->pending_callback = false;

    pimpl->watch_thread = std::thread(&HeroicWatcher::watch_loop, this);
  }

  void HeroicWatcher::stop() {
    std::unique_lock<std::mutex> lock(pimpl->mutex);

    if (!pimpl->running) {
      return;  // Not running
    }

    pimpl->stop_requested = true;
    pimpl->running = false;

    // Wake up the watch thread by closing the inotify fd
    if (pimpl->inotify_fd >= 0) {
      close(pimpl->inotify_fd);
      pimpl->inotify_fd = -1;
    }

    lock.unlock();  // safe: unique_lock supports explicit unlock

    if (pimpl->watch_thread.joinable()) {
      pimpl->watch_thread.join();
    }

    lock.lock();
    pimpl->watch_descriptors.clear();
  }

  bool HeroicWatcher::is_watching() const {
    std::lock_guard<std::mutex> lock(pimpl->mutex);
    return pimpl->running;
  }

}  // namespace platf::heroic
