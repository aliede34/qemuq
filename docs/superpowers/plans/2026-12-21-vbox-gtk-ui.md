# VirtualBox-Style GTK3 UI & Linux/Windows CI Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Transform QEMU's built-in GTK3 UI (`ui/gtk.c`) into a VirtualBox 7-inspired interface (HeaderBar-style toolbar, collapsible left sidebar, bottom status bar) and add GitHub Actions CI builds for Linux and Windows.

**Architecture:** Modularize all new VirtualBox-style GTK3 widgets, CSS styling, and QEMU device/snapshot/system-info helpers into `ui/gtk-vbox.c` (declared in `include/ui/gtk.h`, compiled via `ui/meson.build`), and wire lifecycle hooks in `ui/gtk.c`. Add `.github/workflows/build.yml` for Linux (`ubuntu-24.04`) and Windows (`windows-latest` + MSYS2 `mingw64`) builds, and update `.agents/environment.json` with `libgtk-3-dev`.

**Tech Stack:** C11/GNU11, GTK3 (>= 3.22), QEMU internal QMP/block/snapshot/machine APIs, Meson/Ninja, GitHub Actions, MSYS2/MinGW-w64.

**Spec:** `docs/superpowers/specs/2026-12-21-vbox-gtk-ui-design.md`

## Global Constraints

- Must compile cleanly with QEMU's compiler flags (`-Werror` compatible) on both Linux GCC 13+ and Windows MinGW-w64 GCC.
- Must use GTK >= 3.22 APIs only (no GTK4-only APIs).
- Must respect `#ifdef CONFIG_VTE`, `#ifdef CONFIG_OPENGL`, `#ifdef G_OS_WIN32` / `CONFIG_WIN32`.
- Top toolbar is a `GtkBox` packed in `s->vbox` below the native OS titlebar (not `gtk_window_set_titlebar()` CSD); `s->menu_bar` remains toggleable.
- Contextual single **Pause / Resume** button (`btn_pause`), disabled when `RUN_STATE_SHUTDOWN`.
- Toolbar, sidebar, and status bar must hide cleanly on fullscreen and restore previous visibility on unfullscreen.

---

### Task 1: VirtualBox-Style GTK3 UI (`include/ui/gtk.h`, `ui/gtk-vbox.c`, `ui/gtk.c`, `ui/meson.build`)

**Files:**
- Modify: `include/ui/gtk.h`
- Create: `ui/gtk-vbox.c`
- Modify: `ui/gtk.c`
- Modify: `ui/meson.build`

**Interfaces:**
- Produces in `include/ui/gtk.h` & `ui/gtk-vbox.c`:
  - `void gd_vbox_apply_css(GtkDisplayState *s);`
  - `GtkWidget *gd_vbox_create_toolbar(GtkDisplayState *s);`
  - `GtkWidget *gd_vbox_create_sidebar(GtkDisplayState *s);`
  - `GtkWidget *gd_vbox_create_statusbar(GtkDisplayState *s);`
  - `void gd_vbox_update_status(GtkDisplayState *s);`
  - `void gd_vbox_refresh_consoles(GtkDisplayState *s);`
  - `void gd_vbox_refresh_devices(GtkDisplayState *s);`
  - `void gd_vbox_refresh_snapshots(GtkDisplayState *s);`
  - `void gd_vbox_refresh_sysinfo(GtkDisplayState *s);`

- [ ] **Step 1:** Extend `GtkDisplayState` in `include/ui/gtk.h` with `vbox_toolbar`, `sidebar_toggle_btn`, `sidebar_revealer`, `sidebar_stack`, `status_bar`, `status_iso_label`, `status_res_label`, `status_grab_label`, `status_state_label`, `btn_pause`, `btn_reset`, `btn_power`, `btn_snapshot`, `sidebar_visible`, and list/box containers for Consoles, Devices, Snapshots, and System Summary, plus prototypes for `gd_vbox_*`.
- [ ] **Step 2:** Create `ui/gtk-vbox.c` implementing CSS styling (`GtkCssProvider`), the top toolbar (`☰` sidebar toggle, VM name + runstate badge, Pause/Resume, Reset, ACPI Poweroff, Take Snapshot, View/Input popover menu, Fullscreen), the collapsible left sidebar (`GtkRevealer` + `GtkStack` with Consoles, Devices/ISO mount-eject via `qmp_blockdev_change_medium`/`qmp_eject`, Snapshots take/restore/delete via `save_snapshot`/`load_snapshot`/`delete_snapshot`, and System Summary via `MachineState`/`current_machine`), and the bottom status bar.
- [ ] **Step 3:** Wire `gd_vbox_*` into `ui/gtk.c` (`gtk_display_init`, `gd_change_runstate`, `gd_update_caption`, `gd_mouse_mode_change`, `gd_switch`, `gd_menu_full_screen`, `gd_rebuild_vc_menu`) and add `'gtk-vbox.c'` to `gtk_ss` in `ui/meson.build`.
- [ ] **Step 4:** Verify `ninja` compiles `qemu-system-x86_64` with `--enable-gtk` and zero warnings.

---

### Task 2: Linux & Windows GitHub Actions CI + DevBox Environment (`.github/workflows/build.yml`, `.agents/environment.json`)

**Files:**
- Create: `.github/workflows/build.yml`
- Modify: `.agents/environment.json`

- [ ] **Step 1:** Update `.agents/environment.json` to include `libgtk-3-dev` and `libvte-2.91-dev` in the idempotent `apt-get install` command.
- [ ] **Step 2:** Create `.github/workflows/build.yml` with:
  - `build-linux` (`ubuntu-24.04`): install QEMU + GTK3 deps + `meson>=1.6.0`, configure `--target-list=x86_64-softmmu --enable-gtk --enable-slirp`, build `qemu-system-x86_64`, run `make check-unit`, upload Linux artifact.
  - `build-windows` (`windows-latest` + `msys2/setup-msys2@v2` `mingw64`): install `mingw-w64-x86_64-gtk3`, `mingw-w64-x86_64-glib2`, `mingw-w64-x86_64-pixman`, `mingw-w64-x86_64-meson`, `mingw-w64-x86_64-ninja`, `mingw-w64-x86_64-libslirp`, etc., configure `--target-list=x86_64-softmmu --enable-gtk --enable-slirp`, build `qemu-system-x86_64.exe`, bundle required MinGW DLLs + GTK schemas/icons, and upload Windows artifact.
- [ ] **Step 3:** Validate YAML syntax and `.agents/environment.json` idempotency.

---

### Task 3: End-to-End Build & Verification

- [ ] **Step 1:** Configure QEMU in `/tmp/qemu-gtk-verify` with `--target-list=x86_64-softmmu --enable-gtk --enable-slirp`.
- [ ] **Step 2:** Build `qemu-system-x86_64` and run `make check-unit`.
- [ ] **Step 3:** Audit `ui/gtk-vbox.c` and `ui/gtk.c` for Windows MinGW-w64 compatibility (`#ifdef CONFIG_VTE`, `#ifdef G_OS_WIN32`, no X11/POSIX-only calls unguarded) and `.github/workflows/build.yml` correctness.
