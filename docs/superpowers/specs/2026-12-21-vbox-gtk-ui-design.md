# VirtualBox-Style GTK3 UI & Linux/Windows CI Design

**Date:** 2026-12-21  
**Status:** Draft (pending builder check and user approval)  
**Target:** `aliede34/qemuq` (`ui/gtk.c`, `include/ui/gtk.h`, `ui/meson.build`, `.github/workflows/build.yml`)

---

## 1. Intent & Why

QEMU's built-in GTK3 display (`ui/gtk.c`) currently provides only a minimal `Machine / View` menu bar above the guest framebuffer (`s->notebook`). The goal is to transform QEMU's built-in GTK3 interface into a modern, VirtualBox 7-inspired desktop UI (**Design 2: HeaderBar + Collapsible Left Sidebar + Bottom Status Bar**) and set up automated **GitHub Actions** builds for both **Linux** and **Windows**.

## 2. Approaches Considered

1. **Approach A — External Desktop VM Manager (Python + PySide6/Qt6):** Build a separate manager app that launches `qemu-system-*` and talks over QMP. *Trade-off:* Great for multi-VM library management, but requires a separate runtime/binary outside QEMU.
2. **Approach B — Extend QEMU's Built-in C/GTK3 UI (`ui/gtk.c`) [Selected]:** Enhance QEMU's native GTK3 frontend directly in C so every `qemu-system-* -display gtk` binary ships with the VirtualBox-style experience out of the box. *Trade-off:* Scoped to a single running VM per QEMU process, but zero extra runtime dependencies and native integration with QEMU's console, block, and snapshot internals.
3. **Approach C — Web / Electron / noVNC Panel:** Browser-based dashboard with noVNC. *Trade-off:* Loses native desktop feel and adds Node/WebView build overhead.

The user selected **Approach B** with **Design 2** and **Linux + Windows** GitHub Actions builds.

## 3. Goals, Non-Goals, and Constraints

### Goals
- **VirtualBox-style Top Toolbar (`GtkBox` packed in `s->vbox`, styled as a HeaderBar — *our call*)**:
  - Packed inside `s->vbox` below the native OS titlebar (rather than `gtk_window_set_titlebar()` CSD) so window decorations, `gd_update_caption()`, and fullscreen hide/restore work identically on both Linux and Windows (MSYS2).
  - Left: Sidebar toggle button (`☰`), VM name + live runstate badge (`Running`, `Paused`, `Stopped`).
  - Center/Right: Quick action buttons — contextual **Pause / Resume** toggle button (`btn_pause`, disabled when `Stopped` since `Reset` restarts a shutdown guest), **Reset**, **ACPI Poweroff**, **Take Snapshot**, **View/Input Menu** popover (grab, zoom, fit, copy, classic menu toggle), and **Fullscreen**.
  - Classic `s->menu_bar` remains in `s->vbox` (hidden by default when the VirtualBox toolbar is active, toggleable via View/Input menu or `-display gtk,show-menubar=on`) so all existing QEMU accelerators and options stay intact.
- **Collapsible Left Sidebar (`GtkRevealer` + `GtkStackSwitcher` / category list)**:
  - **Consoles**: Switch between VGA/GFX consoles and VTE serial/monitor consoles (`s->vcs`), plus untabify/detach toggle.
  - **Devices**: View attached block/CD-ROM devices and mount/eject ISO images via a native `GtkFileChooserDialog` (using QEMU blockdev/eject APIs).
  - **Snapshots**: List existing VM snapshots, **Take** a new snapshot (with name prompt), **Restore** selected snapshot, and **Delete** selected snapshot.
  - **System Summary**: Read-only live overview of machine type, vCPU count, RAM size, active accelerator (KVM/TCG/WHPX), and display/network summary.
- **Bottom Status Bar (`GtkBox`)**:
  - Compact indicators for: **CD/ISO**, **Network**, **Guest Resolution**, **Keyboard/Mouse Grab** (showing host release key `Ctrl+Alt+G`), and **VM RunState**.
- **CSS Styling (`GtkCssProvider`)**:
  - Clean VirtualBox-inspired neutral/dark-accent styling for headerbar, sidebar, status bar, and state badges, compatible with standard GTK3 themes on Linux and Windows.
- **Cross-Platform GitHub Actions (`.github/workflows/build.yml`)**:
  - `build-linux`: Ubuntu 24.04, installs QEMU + GTK3 dependencies, configures `--target-list=x86_64-softmmu --enable-gtk --enable-slirp`, builds `qemu-system-x86_64`, runs `make check-unit`, and uploads Linux artifact.
  - `build-windows`: `windows-latest` with `msys2/setup-msys2@v2` (`mingw64`), installs `mingw-w64-x86_64-gtk3` and QEMU build deps, configures `--target-list=x86_64-softmmu --enable-gtk --enable-slirp`, builds `qemu-system-x86_64.exe`, bundles required MSYS2 DLLs, and uploads Windows artifact.
- **DevBox Environment Sync**:
  - Update `.agents/environment.json` to include `libgtk-3-dev` so remote dev environments can also compile and test GTK3 locally.

### Non-Goals
- Multi-VM library / profile manager before QEMU launches (single-VM in-process UI only).
- Modifying QEMU's core CPU/TCG/KVM/device emulation.
- Enabling VTE on Windows (must remain guarded by `#ifdef CONFIG_VTE`).

### Constraints
- Must compile cleanly with QEMU's compiler flags (`-Werror` compatible, C11/GNU11) on both Linux GCC 13+ and Windows MinGW-w64 GCC.
- Must use GTK >= 3.22 APIs only (no GTK4-only APIs).
- Must hide HeaderBar, sidebar, and status bar cleanly when entering fullscreen mode, and restore previous visibility when exiting fullscreen.
- Must use standard Freedesktop/GTK icon names available in both Linux Adwaita and MSYS2 Windows icon themes (with text/unicode fallbacks where appropriate).

## 4. Architecture & File Layout

- `include/ui/gtk.h`:
  - Extend `GtkDisplayState` with pointers for `vbox_toolbar`, `sidebar_toggle_btn`, `sidebar_revealer`, `sidebar_stack`, `status_bar`, status labels (`status_iso_label`, `status_res_label`, `status_grab_label`, `status_state_label`), action buttons (`btn_pause`, `btn_reset`, `btn_power`, `btn_snapshot`), and `sidebar_visible` state.
  - Declare helper functions implemented in `ui/gtk-vbox.c` (e.g., `gd_vbox_apply_css`, `gd_vbox_create_toolbar`, `gd_vbox_create_sidebar`, `gd_vbox_create_statusbar`, `gd_vbox_update_status`, `gd_vbox_refresh_devices`, `gd_vbox_refresh_snapshots`).
- `ui/gtk.c`:
  - Replace/augment top chrome in `gtk_display_init()` with `gd_vbox_create_headerbar()`, horizontal `GtkBox` (`sidebar_revealer` + `s->notebook`), and `gd_vbox_create_statusbar()`.
  - Keep `s->menu_bar` accessible or folded into the HeaderBar's View/Machine popover/menu so all existing QEMU shortcuts and callbacks (`gd_menu_*`) continue to work.
  - Hook `gd_change_runstate()`, `gd_update_caption()`, `gd_mouse_mode_change()`, `gd_switch()`, and `gd_menu_full_screen()` to update the HeaderBar, sidebar, and status bar.
- `ui/gtk-vbox.c`:
  - Self-contained implementation of the VirtualBox-style UI panels, CSS styling, device/ISO chooser, snapshot operations, and system summary using QEMU's internal QMP/snapshot/machine APIs.
- `ui/meson.build`:
  - Add `'gtk-vbox.c'` to `gtk_ss`.
- `.github/workflows/build.yml`:
  - Linux (`ubuntu-24.04`) and Windows (`windows-latest` + `msys2/setup-msys2@v2`) CI build & artifact upload.

## 5. Open / Builder-Resolved Details

- Exact internal QEMU headers/functions for enumerating block backends (`bdrv_next` / `blk_all_next`), changing CD-ROM media (`qmp_blockdev_change_medium` / `qmp_eject`), and listing/managing snapshots (`bdrv_snapshot_list`, `save_snapshot`, `load_snapshot`, `delete_snapshot`) are left to the builder to verify against the current tree's headers.
- Exact GTK3 CSS rules and widget spacing are left to the builder, provided they respect system light/dark themes without unreadable contrast.
