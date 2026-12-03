#pragma once

#include <memory>
#include <string>

namespace Astra
{
// Notification-area icon for the long-running bridge (Windows only; elsewhere a no-op).
// While it exists, minimizing the console window hides it to the tray; clicking the
// icon brings the window back, and its menu can show/hide the window or quit Astra.
// Hiding needs a classic console window: under Windows Terminal the icon still
// appears, but the window cannot be hidden and the Show/Hide item is disabled.
class TrayIcon
{
  public:
    explicit TrayIcon(const std::string &Tooltip);
    ~TrayIcon();
    TrayIcon(const TrayIcon &) = delete;
    TrayIcon &operator=(const TrayIcon &) = delete;
    // One line for the startup banner describing what the tray offers here, or empty.
    std::string Hint() const;

  private:
    struct State;
    std::unique_ptr<State> Impl;
};
} // namespace Astra
