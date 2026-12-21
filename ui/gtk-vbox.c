/*
 * VirtualBox-inspired GTK3 UI panels, toolbar, sidebar, and status bar
 *
 * Copyright (c) 2026 QEMU contributors
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-block.h"
#include "qapi/qapi-commands-control.h"
#include "qapi/qapi-commands-machine.h"
#include "qapi/qapi-commands-misc.h"
#include "qemu/accel.h"
#include "qemu/cutils.h"
#include "qemu/units.h"
#include "block/snapshot.h"
#include "migration/snapshot.h"
#include "hw/core/boards.h"
#include "net/net.h"
#include "system/runstate.h"
#include "system/system.h"
#include "ui/console.h"
#include "ui/gtk.h"

#include <glib/gi18n.h>

static void gd_vbox_clear_container(GtkWidget *container)
{
    GList *children = gtk_container_get_children(GTK_CONTAINER(container));

    for (GList *l = children; l != NULL; l = l->next) {
        gtk_widget_destroy(GTK_WIDGET(l->data));
    }
    g_list_free(children);
}

static void gd_vbox_show_error(GtkDisplayState *s, const char *title,
                               Error *err)
{
    GtkWidget *dialog;

    if (!err) {
        return;
    }

    dialog = gtk_message_dialog_new(GTK_WINDOW(s->window),
                                    GTK_DIALOG_DESTROY_WITH_PARENT,
                                    GTK_MESSAGE_ERROR,
                                    GTK_BUTTONS_CLOSE,
                                    "%s: %s",
                                    title,
                                    error_get_pretty(err));
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    error_free(err);
}

static VirtualConsole *gd_vbox_current_vc(GtkDisplayState *s)
{
    gint page;
    guint i;

    if (!s->notebook || !s->vcs) {
        return NULL;
    }

    page = gtk_notebook_get_current_page(GTK_NOTEBOOK(s->notebook));
    if (page < 0) {
        return NULL;
    }

    for (i = 0; i < s->vcs->len; i++) {
        VirtualConsole *vc = g_ptr_array_index(s->vcs, i);
        if (gtk_notebook_page_num(GTK_NOTEBOOK(s->notebook), vc->tab_item) ==
            page) {
            return vc;
        }
    }
    return NULL;
}

static const char *gd_vbox_runstate_label(RunState state,
                                          const char **css_class)
{
    switch (state) {
    case RUN_STATE_RUNNING:
        if (css_class) {
            *css_class = "vbox-badge-running";
        }
        return _("Running");
    case RUN_STATE_PAUSED:
    case RUN_STATE_DEBUG:
    case RUN_STATE_SUSPENDED:
    case RUN_STATE_WATCHDOG:
    case RUN_STATE_IO_ERROR:
        if (css_class) {
            *css_class = "vbox-badge-paused";
        }
        return _("Paused");
    case RUN_STATE_SHUTDOWN:
    case RUN_STATE_FINISH_MIGRATE:
    case RUN_STATE_POSTMIGRATE:
    case RUN_STATE_PRELAUNCH:
        if (css_class) {
            *css_class = "vbox-badge-stopped";
        }
        return _("Stopped");
    default:
        if (css_class) {
            *css_class = "vbox-badge-paused";
        }
        return RunState_str(state);
    }
}

void gd_vbox_apply_css(GtkDisplayState *s)
{
    static const char *css =
        ".vbox-toolbar {"
        "  padding: 4px 8px;"
        "  border-bottom: 1px solid alpha(@theme_fg_color, 0.14);"
        "  background-color: shade(@theme_bg_color, 0.96);"
        "}"
        ".vbox-title {"
        "  font-weight: 700;"
        "  font-size: 105%;"
        "  padding: 0 4px;"
        "}"
        ".vbox-badge {"
        "  border-radius: 10px;"
        "  padding: 2px 8px;"
        "  font-size: 85%;"
        "  font-weight: 600;"
        "}"
        ".vbox-badge-running {"
        "  background-color: alpha(#2e7d32, 0.18);"
        "  color: #2e7d32;"
        "}"
        ".vbox-badge-paused {"
        "  background-color: alpha(#ed6c02, 0.18);"
        "  color: #ed6c02;"
        "}"
        ".vbox-badge-stopped {"
        "  background-color: alpha(#c62828, 0.18);"
        "  color: #c62828;"
        "}"
        ".vbox-sidebar {"
        "  border-right: 1px solid alpha(@theme_fg_color, 0.14);"
        "  background-color: shade(@theme_bg_color, 0.98);"
        "}"
        ".vbox-sidebar-header {"
        "  padding: 6px 8px;"
        "  border-bottom: 1px solid alpha(@theme_fg_color, 0.10);"
        "}"
        ".vbox-card {"
        "  padding: 8px;"
        "  margin: 4px 6px;"
        "  border-radius: 6px;"
        "  border: 1px solid alpha(@theme_fg_color, 0.12);"
        "  background-color: @theme_base_color;"
        "}"
        ".vbox-statusbar {"
        "  padding: 3px 8px;"
        "  border-top: 1px solid alpha(@theme_fg_color, 0.14);"
        "  background-color: shade(@theme_bg_color, 0.96);"
        "  font-size: 88%;"
        "}"
        ".vbox-status-item {"
        "  padding: 0 6px;"
        "}"
        ".vbox-muted {"
        "  opacity: 0.72;"
        "  font-size: 90%;"
        "}";

    GtkCssProvider *provider = gtk_css_provider_new();
    GdkScreen *screen = gtk_widget_get_screen(s->window);

    gtk_css_provider_load_from_data(provider, css, -1, NULL);
    gtk_style_context_add_provider_for_screen(
        screen, GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

/* Toolbar helpers */

static GtkWidget *gd_vbox_make_action_btn(const char *icon_name,
                                          const char *label_text,
                                          const char *tooltip)
{
    GtkWidget *btn = gtk_button_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *img = gtk_image_new_from_icon_name(icon_name,
                                                  GTK_ICON_SIZE_BUTTON);
    GtkWidget *lbl = gtk_label_new(label_text);

    gtk_box_pack_start(GTK_BOX(box), img, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(btn), box);
    gtk_widget_set_tooltip_text(btn, tooltip);
    gtk_button_set_relief(GTK_BUTTON(btn), GTK_RELIEF_NONE);
    return btn;
}

static void gd_vbox_update_pause_btn(GtkDisplayState *s, RunState state)
{
    GtkWidget *box;
    GList *children;
    GtkWidget *img = NULL;
    GtkWidget *lbl = NULL;

    if (!s->btn_pause) {
        return;
    }

    box = gtk_bin_get_child(GTK_BIN(s->btn_pause));
    if (box && GTK_IS_CONTAINER(box)) {
        children = gtk_container_get_children(GTK_CONTAINER(box));
        if (children) {
            img = GTK_WIDGET(children->data);
            if (children->next) {
                lbl = GTK_WIDGET(children->next->data);
            }
            g_list_free(children);
        }
    }

    if (state == RUN_STATE_SHUTDOWN) {
        gtk_widget_set_sensitive(s->btn_pause, FALSE);
        if (img) {
            gtk_image_set_from_icon_name(GTK_IMAGE(img),
                                         "media-playback-start-symbolic",
                                         GTK_ICON_SIZE_BUTTON);
        }
        if (lbl) {
            gtk_label_set_text(GTK_LABEL(lbl), _("Stopped"));
        }
        gtk_widget_set_tooltip_text(s->btn_pause,
                                    _("VM is stopped (use Reset to restart)"));
    } else if (runstate_is_running()) {
        gtk_widget_set_sensitive(s->btn_pause, TRUE);
        if (img) {
            gtk_image_set_from_icon_name(GTK_IMAGE(img),
                                         "media-playback-pause-symbolic",
                                         GTK_ICON_SIZE_BUTTON);
        }
        if (lbl) {
            gtk_label_set_text(GTK_LABEL(lbl), _("Pause"));
        }
        gtk_widget_set_tooltip_text(s->btn_pause, _("Pause VM execution"));
    } else {
        gtk_widget_set_sensitive(s->btn_pause, TRUE);
        if (img) {
            gtk_image_set_from_icon_name(GTK_IMAGE(img),
                                         "media-playback-start-symbolic",
                                         GTK_ICON_SIZE_BUTTON);
        }
        if (lbl) {
            gtk_label_set_text(GTK_LABEL(lbl), _("Resume"));
        }
        gtk_widget_set_tooltip_text(s->btn_pause, _("Resume VM execution"));
    }
}

static void on_sidebar_toggled(GtkToggleButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;
    gboolean active = gtk_toggle_button_get_active(btn);

    s->sidebar_visible = active;
    if (s->sidebar_revealer) {
        gtk_revealer_set_reveal_child(GTK_REVEALER(s->sidebar_revealer),
                                      active);
    }
    if (active) {
        gd_vbox_refresh_consoles(s);
        gd_vbox_refresh_devices(s);
        gd_vbox_refresh_snapshots(s);
        gd_vbox_refresh_sysinfo(s);
    }
}

static void on_pause_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->pause_item) {
        gtk_menu_item_activate(GTK_MENU_ITEM(s->pause_item));
    }
}

static void on_reset_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->reset_item) {
        gtk_menu_item_activate(GTK_MENU_ITEM(s->reset_item));
    }
}

static void on_power_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->powerdown_item) {
        gtk_menu_item_activate(GTK_MENU_ITEM(s->powerdown_item));
    }
}

static void gd_vbox_take_snapshot_dialog(GtkDisplayState *s)
{
    GtkWidget *dialog;
    GtkWidget *content;
    GtkWidget *entry;
    GtkWidget *lbl;
    g_autoptr(GDateTime) now = g_date_time_new_now_local();
    g_autofree char *default_name = NULL;
    Error *err = NULL;

    default_name = g_date_time_format(now, "snap-%Y%m%d-%H%M%S");

    dialog = gtk_dialog_new_with_buttons(
        _("Take Snapshot"),
        GTK_WINDOW(s->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        _("_Cancel"), GTK_RESPONSE_CANCEL,
        _("_Take"), GTK_RESPONSE_ACCEPT,
        NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);

    content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);
    gtk_box_set_spacing(GTK_BOX(content), 8);

    lbl = gtk_label_new(_("Snapshot name:"));
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(entry), default_name);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);

    gtk_box_pack_start(GTK_BOX(content), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), entry, FALSE, FALSE, 0);
    gtk_widget_show_all(content);

    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        const char *name = gtk_entry_get_text(GTK_ENTRY(entry));
        if (name && *name) {
            save_snapshot(name, true, NULL, false, NULL, &err);
            if (err) {
                gd_vbox_show_error(s, _("Failed to take snapshot"), err);
            } else {
                gd_vbox_refresh_snapshots(s);
            }
        }
    }

    gtk_widget_destroy(dialog);
}

static void on_snapshot_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;
    gd_vbox_take_snapshot_dialog(s);
}

static void on_fullscreen_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->full_screen_item) {
        gtk_menu_item_activate(GTK_MENU_ITEM(s->full_screen_item));
    }
}

static void on_pop_grab_toggled(GtkToggleButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->vbox_syncing_ui || !s->grab_item) {
        return;
    }
    gtk_menu_item_activate(GTK_MENU_ITEM(s->grab_item));
}

static void on_pop_zoom_in(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->zoom_in_item) {
        gtk_menu_item_activate(GTK_MENU_ITEM(s->zoom_in_item));
    }
}

static void on_pop_zoom_out(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->zoom_out_item) {
        gtk_menu_item_activate(GTK_MENU_ITEM(s->zoom_out_item));
    }
}

static void on_pop_zoom_fixed(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->zoom_fixed_item) {
        gtk_menu_item_activate(GTK_MENU_ITEM(s->zoom_fixed_item));
    }
}

static void on_pop_zoom_fit_toggled(GtkToggleButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->vbox_syncing_ui || !s->zoom_fit_item) {
        return;
    }
    gtk_menu_item_activate(GTK_MENU_ITEM(s->zoom_fit_item));
}

#ifdef CONFIG_VTE
static void on_pop_copy_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->copy_item) {
        gtk_menu_item_activate(GTK_MENU_ITEM(s->copy_item));
    }
}
#endif

static void on_pop_untabify_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->untabify_item) {
        gtk_menu_item_activate(GTK_MENU_ITEM(s->untabify_item));
    }
}

static void on_pop_menubar_toggled(GtkToggleButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->vbox_syncing_ui || !s->show_menubar_item) {
        return;
    }
    gtk_menu_item_activate(GTK_MENU_ITEM(s->show_menubar_item));
}

static GtkWidget *gd_vbox_create_view_popover(GtkDisplayState *s)
{
    GtkWidget *popover = gtk_popover_new(NULL);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *zoom_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *btn_zin;
    GtkWidget *btn_zout;
    GtkWidget *btn_zfit;
    GtkWidget *btn_untab;

    gtk_container_set_border_width(GTK_CONTAINER(box), 8);

    s->pop_grab_check =
        gtk_check_button_new_with_label(_("Grab Input (Ctrl+Alt+G)"));
    g_signal_connect(s->pop_grab_check, "toggled",
                     G_CALLBACK(on_pop_grab_toggled), s);
    gtk_box_pack_start(GTK_BOX(box), s->pop_grab_check, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(box),
                       gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),
                       FALSE, FALSE, 2);

    btn_zout = gtk_button_new_with_label(_("Zoom -"));
    btn_zfit = gtk_button_new_with_label("1:1");
    btn_zin = gtk_button_new_with_label(_("Zoom +"));
    g_signal_connect(btn_zout, "clicked", G_CALLBACK(on_pop_zoom_out), s);
    g_signal_connect(btn_zfit, "clicked", G_CALLBACK(on_pop_zoom_fixed), s);
    g_signal_connect(btn_zin, "clicked", G_CALLBACK(on_pop_zoom_in), s);
    gtk_box_pack_start(GTK_BOX(zoom_row), btn_zout, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(zoom_row), btn_zfit, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(zoom_row), btn_zin, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), zoom_row, FALSE, FALSE, 0);

    s->pop_zoom_fit_check = gtk_check_button_new_with_label(_("Zoom To Fit"));
    g_signal_connect(s->pop_zoom_fit_check, "toggled",
                     G_CALLBACK(on_pop_zoom_fit_toggled), s);
    gtk_box_pack_start(GTK_BOX(box), s->pop_zoom_fit_check, FALSE, FALSE, 0);

#ifdef CONFIG_VTE
    s->pop_copy_btn = gtk_button_new_with_label(_("Copy Terminal Text"));
    gtk_button_set_relief(GTK_BUTTON(s->pop_copy_btn), GTK_RELIEF_NONE);
    gtk_widget_set_halign(s->pop_copy_btn, GTK_ALIGN_FILL);
    g_signal_connect(s->pop_copy_btn, "clicked",
                     G_CALLBACK(on_pop_copy_clicked), s);
    gtk_box_pack_start(GTK_BOX(box), s->pop_copy_btn, FALSE, FALSE, 0);
#endif

    btn_untab = gtk_button_new_with_label(_("Detach Current Tab"));
    gtk_button_set_relief(GTK_BUTTON(btn_untab), GTK_RELIEF_NONE);
    g_signal_connect(btn_untab, "clicked",
                     G_CALLBACK(on_pop_untabify_clicked), s);
    gtk_box_pack_start(GTK_BOX(box), btn_untab, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(box),
                       gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),
                       FALSE, FALSE, 2);

    s->pop_menubar_check =
        gtk_check_button_new_with_label(_("Show Classic Menubar (Ctrl+Alt+M)"));
    g_signal_connect(s->pop_menubar_check, "toggled",
                     G_CALLBACK(on_pop_menubar_toggled), s);
    gtk_box_pack_start(GTK_BOX(box), s->pop_menubar_check, FALSE, FALSE, 0);

    gtk_container_add(GTK_CONTAINER(popover), box);
    gtk_widget_show_all(box);
    return popover;
}

GtkWidget *gd_vbox_create_toolbar(GtkDisplayState *s)
{
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    GtkWidget *view_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *view_img;
    GtkWidget *view_lbl;
    GtkWidget *sidebar_img;

    s->vbox_toolbar = bar;
    gtk_style_context_add_class(gtk_widget_get_style_context(bar),
                                "vbox-toolbar");

    /* Left: sidebar toggle + VM name + live runstate badge */
    s->sidebar_toggle_btn = gtk_toggle_button_new();
    sidebar_img = gtk_image_new_from_icon_name("open-menu-symbolic",
                                               GTK_ICON_SIZE_BUTTON);
    gtk_container_add(GTK_CONTAINER(s->sidebar_toggle_btn), sidebar_img);
    gtk_button_set_relief(GTK_BUTTON(s->sidebar_toggle_btn), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(s->sidebar_toggle_btn,
                                _("Toggle Details Sidebar"));
    g_signal_connect(s->sidebar_toggle_btn, "toggled",
                     G_CALLBACK(on_sidebar_toggled), s);
    gtk_box_pack_start(GTK_BOX(bar), s->sidebar_toggle_btn, FALSE, FALSE, 0);

    s->toolbar_title_label = gtk_label_new(qemu_name ? qemu_name : "QEMU");
    gtk_style_context_add_class(
        gtk_widget_get_style_context(s->toolbar_title_label), "vbox-title");
    gtk_box_pack_start(GTK_BOX(bar), s->toolbar_title_label, FALSE, FALSE, 0);

    s->toolbar_state_badge = gtk_label_new(_("Running"));
    gtk_style_context_add_class(
        gtk_widget_get_style_context(s->toolbar_state_badge), "vbox-badge");
    gtk_box_pack_start(GTK_BOX(bar), s->toolbar_state_badge, FALSE, FALSE, 0);

    /* Spacer */
    gtk_box_pack_start(GTK_BOX(bar), spacer, TRUE, TRUE, 0);

    /* Right: quick action buttons */
    s->btn_pause = gd_vbox_make_action_btn("media-playback-pause-symbolic",
                                           _("Pause"),
                                           _("Pause / Resume VM"));
    g_signal_connect(s->btn_pause, "clicked", G_CALLBACK(on_pause_clicked), s);
    gtk_box_pack_start(GTK_BOX(bar), s->btn_pause, FALSE, FALSE, 0);

    s->btn_reset = gd_vbox_make_action_btn("view-refresh-symbolic",
                                           _("Reset"),
                                           _("Reset VM"));
    g_signal_connect(s->btn_reset, "clicked", G_CALLBACK(on_reset_clicked), s);
    gtk_box_pack_start(GTK_BOX(bar), s->btn_reset, FALSE, FALSE, 0);

    s->btn_power = gd_vbox_make_action_btn("system-shutdown-symbolic",
                                           _("Power Off"),
                                           _("Send ACPI Poweroff"));
    g_signal_connect(s->btn_power, "clicked", G_CALLBACK(on_power_clicked), s);
    gtk_box_pack_start(GTK_BOX(bar), s->btn_power, FALSE, FALSE, 0);

    s->btn_snapshot = gd_vbox_make_action_btn("camera-photo-symbolic",
                                              _("Snapshot"),
                                              _("Take VM Snapshot"));
    g_signal_connect(s->btn_snapshot, "clicked",
                     G_CALLBACK(on_snapshot_clicked), s);
    gtk_box_pack_start(GTK_BOX(bar), s->btn_snapshot, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(bar),
                       gtk_separator_new(GTK_ORIENTATION_VERTICAL),
                       FALSE, FALSE, 2);

    /* View / Input popover */
    s->view_popover_btn = gtk_menu_button_new();
    view_img = gtk_image_new_from_icon_name("preferences-system-symbolic",
                                            GTK_ICON_SIZE_BUTTON);
    view_lbl = gtk_label_new(_("View / Input"));
    gtk_box_pack_start(GTK_BOX(view_box), view_img, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(view_box), view_lbl, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(s->view_popover_btn), view_box);
    gtk_button_set_relief(GTK_BUTTON(s->view_popover_btn), GTK_RELIEF_NONE);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(s->view_popover_btn),
                                gd_vbox_create_view_popover(s));
    gtk_box_pack_start(GTK_BOX(bar), s->view_popover_btn, FALSE, FALSE, 0);

    s->btn_fullscreen = gd_vbox_make_action_btn("view-fullscreen-symbolic",
                                                _("Fullscreen"),
                                                _("Toggle Fullscreen (Ctrl+Alt+F)"));
    g_signal_connect(s->btn_fullscreen, "clicked",
                     G_CALLBACK(on_fullscreen_clicked), s);
    gtk_box_pack_start(GTK_BOX(bar), s->btn_fullscreen, FALSE, FALSE, 0);

    return bar;
}

/* Sidebar: Consoles panel */

static void on_console_row_clicked(GtkButton *btn, gpointer opaque)
{
    VirtualConsole *vc = opaque;
    GtkDisplayState *s = vc->s;
    gint page;

    if (vc->window) {
        gtk_window_present(GTK_WINDOW(vc->window));
        return;
    }

    page = gtk_notebook_page_num(GTK_NOTEBOOK(s->notebook), vc->tab_item);
    if (page >= 0) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(s->notebook), page);
        if (vc->focus) {
            gtk_widget_grab_focus(vc->focus);
        }
    }
}

static void on_console_untabify_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;

    if (s->untabify_item) {
        gtk_menu_item_activate(GTK_MENU_ITEM(s->untabify_item));
    }
}

void gd_vbox_refresh_consoles(GtkDisplayState *s)
{
    VirtualConsole *cur;
    guint i;

    if (!s->consoles_list || !s->vcs) {
        return;
    }

    gd_vbox_clear_container(s->consoles_list);
    cur = gd_vbox_current_vc(s);

    for (i = 0; i < s->vcs->len; i++) {
        VirtualConsole *vc = g_ptr_array_index(s->vcs, i);
        GtkWidget *btn = gtk_button_new();
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        const char *icon_name = (vc->type == GD_VC_GFX) ?
            "video-display-symbolic" : "utilities-terminal-symbolic";
        GtkWidget *img = gtk_image_new_from_icon_name(icon_name,
                                                      GTK_ICON_SIZE_MENU);
        g_autofree char *text = g_strdup_printf(
            "%s%s%s",
            vc->label ? vc->label : _("Console"),
            (vc == cur) ? _("  [Active]") : "",
            vc->window ? _("  [Detached]") : "");
        GtkWidget *lbl = gtk_label_new(text);

        gtk_widget_set_halign(lbl, GTK_ALIGN_START);
        gtk_box_pack_start(GTK_BOX(row), img, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), lbl, TRUE, TRUE, 0);
        gtk_container_add(GTK_CONTAINER(btn), row);
        gtk_button_set_relief(GTK_BUTTON(btn), GTK_RELIEF_NONE);
        g_signal_connect(btn, "clicked",
                         G_CALLBACK(on_console_row_clicked), vc);
        gtk_box_pack_start(GTK_BOX(s->consoles_list), btn, FALSE, FALSE, 0);
    }

    gtk_widget_show_all(s->consoles_list);
}

/* Sidebar: Devices panel */

static void on_mount_iso_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;
    const char *device = g_object_get_data(G_OBJECT(btn), "qemu-device");
    GtkWidget *dialog;
    GtkFileFilter *filter_iso;
    GtkFileFilter *filter_all;

    if (!device) {
        return;
    }

    dialog = gtk_file_chooser_dialog_new(
        _("Select ISO Image"),
        GTK_WINDOW(s->window),
        GTK_FILE_CHOOSER_ACTION_OPEN,
        _("_Cancel"), GTK_RESPONSE_CANCEL,
        _("_Mount"), GTK_RESPONSE_ACCEPT,
        NULL);

    filter_iso = gtk_file_filter_new();
    gtk_file_filter_set_name(filter_iso, _("ISO / Optical Images (*.iso, *.img)"));
    gtk_file_filter_add_pattern(filter_iso, "*.iso");
    gtk_file_filter_add_pattern(filter_iso, "*.ISO");
    gtk_file_filter_add_pattern(filter_iso, "*.img");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter_iso);

    filter_all = gtk_file_filter_new();
    gtk_file_filter_set_name(filter_all, _("All Files"));
    gtk_file_filter_add_pattern(filter_all, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter_all);

    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        g_autofree char *filename =
            gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        Error *err = NULL;

        qmp_blockdev_change_medium(device, NULL, filename, NULL,
                                   true, true, false, 0, &err);
        if (err) {
            gd_vbox_show_error(s, _("Failed to mount ISO"), err);
        }
        gd_vbox_refresh_devices(s);
        gd_vbox_update_status(s);
    }

    gtk_widget_destroy(dialog);
}

static void on_eject_iso_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;
    const char *device = g_object_get_data(G_OBJECT(btn), "qemu-device");
    Error *err = NULL;

    if (!device) {
        return;
    }

    qmp_eject(device, NULL, true, true, &err);
    if (err) {
        gd_vbox_show_error(s, _("Failed to eject media"), err);
    }
    gd_vbox_refresh_devices(s);
    gd_vbox_update_status(s);
}

static void on_devices_refresh_clicked(GtkButton *btn, gpointer opaque)
{
    gd_vbox_refresh_devices((GtkDisplayState *)opaque);
}

void gd_vbox_refresh_devices(GtkDisplayState *s)
{
    BlockInfoList *block_list;
    BlockInfoList *info;
    bool any = false;

    if (!s->devices_list) {
        return;
    }

    gd_vbox_clear_container(s->devices_list);
    block_list = qmp_query_block(false, false, NULL);

    for (info = block_list; info != NULL; info = info->next) {
        BlockInfo *bi = info->value;
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        const char *icon_name = bi->removable ?
            "drive-optical-symbolic" : "drive-harddisk-symbolic";
        GtkWidget *img = gtk_image_new_from_icon_name(icon_name,
                                                      GTK_ICON_SIZE_MENU);
        g_autofree char *title = g_strdup_printf(
            "%s (%s)", bi->device, bi->removable ? _("CD-ROM") : _("Disk"));
        GtkWidget *title_lbl = gtk_label_new(title);
        g_autofree char *media_text = NULL;
        GtkWidget *media_lbl;

        any = true;
        gtk_style_context_add_class(gtk_widget_get_style_context(card),
                                    "vbox-card");
        gtk_widget_set_halign(title_lbl, GTK_ALIGN_START);
        gtk_box_pack_start(GTK_BOX(hdr), img, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(hdr), title_lbl, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(card), hdr, FALSE, FALSE, 0);

        if (bi->inserted && bi->inserted->file) {
            g_autofree char *base = g_path_get_basename(bi->inserted->file);
            media_text = g_strdup_printf(_("Media: %s"), base);
        } else {
            media_text = g_strdup(_("Media: Empty"));
        }
        media_lbl = gtk_label_new(media_text);
        gtk_label_set_ellipsize(GTK_LABEL(media_lbl), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_halign(media_lbl, GTK_ALIGN_START);
        gtk_style_context_add_class(gtk_widget_get_style_context(media_lbl),
                                    "vbox-muted");
        gtk_box_pack_start(GTK_BOX(card), media_lbl, FALSE, FALSE, 0);

        if (bi->removable) {
            GtkWidget *btn_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
            GtkWidget *btn_mount = gtk_button_new_with_label(_("Mount ISO..."));
            GtkWidget *btn_eject = gtk_button_new_with_label(_("Eject"));

            g_object_set_data_full(G_OBJECT(btn_mount), "qemu-device",
                                   g_strdup(bi->device), g_free);
            g_object_set_data_full(G_OBJECT(btn_eject), "qemu-device",
                                   g_strdup(bi->device), g_free);
            gtk_widget_set_sensitive(btn_eject, bi->inserted != NULL);

            g_signal_connect(btn_mount, "clicked",
                             G_CALLBACK(on_mount_iso_clicked), s);
            g_signal_connect(btn_eject, "clicked",
                             G_CALLBACK(on_eject_iso_clicked), s);

            gtk_box_pack_start(GTK_BOX(btn_row), btn_mount, TRUE, TRUE, 0);
            gtk_box_pack_start(GTK_BOX(btn_row), btn_eject, FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(card), btn_row, FALSE, FALSE, 0);
        }

        gtk_box_pack_start(GTK_BOX(s->devices_list), card, FALSE, FALSE, 0);
    }

    qapi_free_BlockInfoList(block_list);

    if (!any) {
        GtkWidget *empty = gtk_label_new(_("No block devices attached."));
        gtk_style_context_add_class(gtk_widget_get_style_context(empty),
                                    "vbox-muted");
        gtk_box_pack_start(GTK_BOX(s->devices_list), empty, FALSE, FALSE, 8);
    }

    gtk_widget_show_all(s->devices_list);
}

/* Sidebar: Snapshots panel */

static void on_snapshot_row_selected(GtkListBox *box, GtkListBoxRow *row,
                                     gpointer opaque)
{
    GtkDisplayState *s = opaque;

    g_clear_pointer(&s->snapshot_selected, g_free);
    if (row) {
        const char *name = g_object_get_data(G_OBJECT(row), "snap-name");
        if (name) {
            s->snapshot_selected = g_strdup(name);
        }
    }
}

static void on_snap_take_clicked(GtkButton *btn, gpointer opaque)
{
    gd_vbox_take_snapshot_dialog((GtkDisplayState *)opaque);
}

static void on_snap_restore_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;
    RunState saved_state;
    Error *err = NULL;

    if (!s->snapshot_selected) {
        return;
    }

    saved_state = runstate_get();
    vm_stop(RUN_STATE_RESTORE_VM);

    if (load_snapshot(s->snapshot_selected, NULL, false, NULL, &err)) {
        load_snapshot_resume(saved_state);
    } else {
        gd_vbox_show_error(s, _("Failed to restore snapshot"), err);
    }
    gd_vbox_refresh_snapshots(s);
    gd_vbox_update_status(s);
}

static void on_snap_delete_clicked(GtkButton *btn, gpointer opaque)
{
    GtkDisplayState *s = opaque;
    Error *err = NULL;

    if (!s->snapshot_selected) {
        return;
    }

    if (!delete_snapshot(s->snapshot_selected, false, NULL, &err)) {
        gd_vbox_show_error(s, _("Failed to delete snapshot"), err);
    }
    g_clear_pointer(&s->snapshot_selected, g_free);
    gd_vbox_refresh_snapshots(s);
}

static void on_snap_refresh_clicked(GtkButton *btn, gpointer opaque)
{
    gd_vbox_refresh_snapshots((GtkDisplayState *)opaque);
}

void gd_vbox_refresh_snapshots(GtkDisplayState *s)
{
    BlockDriverState *bs;
    QEMUSnapshotInfo *sn_tab = NULL;
    Error *err = NULL;
    int nb_sns, i;

    if (!s->snapshots_list) {
        return;
    }

    g_clear_pointer(&s->snapshot_selected, g_free);
    gd_vbox_clear_container(s->snapshots_list);

    GRAPH_RDLOCK_GUARD_MAINLOOP();

    bs = bdrv_all_find_vmstate_bs(NULL, false, NULL, &err);
    if (!bs) {
        GtkWidget *lbl = gtk_label_new(
            _("No snapshot-capable disk (e.g. qcow2) attached."));
        gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
        gtk_style_context_add_class(gtk_widget_get_style_context(lbl),
                                    "vbox-muted");
        gtk_list_box_insert(GTK_LIST_BOX(s->snapshots_list), lbl, -1);
        gtk_widget_show_all(s->snapshots_list);
        error_free(err);
        return;
    }

    nb_sns = bdrv_snapshot_list(bs, &sn_tab);
    if (nb_sns <= 0) {
        GtkWidget *lbl = gtk_label_new(_("No snapshots yet."));
        gtk_style_context_add_class(gtk_widget_get_style_context(lbl),
                                    "vbox-muted");
        gtk_list_box_insert(GTK_LIST_BOX(s->snapshots_list), lbl, -1);
        gtk_widget_show_all(s->snapshots_list);
        g_free(sn_tab);
        return;
    }

    for (i = 0; i < nb_sns; i++) {
        QEMUSnapshotInfo *sn = &sn_tab[i];
        GtkWidget *row = gtk_list_box_row_new();
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        GtkWidget *name_lbl = gtk_label_new(sn->name);
        g_autoptr(GDateTime) dt =
            g_date_time_new_from_unix_local(sn->date_sec);
        g_autofree char *date_str =
            dt ? g_date_time_format(dt, "%Y-%m-%d %H:%M:%S") : g_strdup("-");
        g_autofree char *meta = g_strdup_printf(
            "ID %s  •  %s  •  %" PRIu64 " MiB",
            sn->id_str, date_str, sn->vm_state_size / MiB);
        GtkWidget *meta_lbl = gtk_label_new(meta);

        gtk_container_set_border_width(GTK_CONTAINER(box), 6);
        gtk_widget_set_halign(name_lbl, GTK_ALIGN_START);
        gtk_widget_set_halign(meta_lbl, GTK_ALIGN_START);
        gtk_style_context_add_class(gtk_widget_get_style_context(meta_lbl),
                                    "vbox-muted");
        gtk_box_pack_start(GTK_BOX(box), name_lbl, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), meta_lbl, FALSE, FALSE, 0);

        gtk_container_add(GTK_CONTAINER(row), box);
        g_object_set_data_full(G_OBJECT(row), "snap-name",
                               g_strdup(sn->name), g_free);
        gtk_list_box_insert(GTK_LIST_BOX(s->snapshots_list), row, -1);
    }

    g_free(sn_tab);
    gtk_widget_show_all(s->snapshots_list);
}

/* Sidebar: System Summary panel */

static void gd_vbox_add_sysinfo_row(GtkWidget *box, const char *key,
                                    const char *val)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *k_lbl = gtk_label_new(key);
    GtkWidget *v_lbl = gtk_label_new(val ? val : "-");

    gtk_widget_set_halign(k_lbl, GTK_ALIGN_START);
    gtk_widget_set_halign(v_lbl, GTK_ALIGN_END);
    gtk_label_set_ellipsize(GTK_LABEL(v_lbl), PANGO_ELLIPSIZE_END);
    gtk_style_context_add_class(gtk_widget_get_style_context(k_lbl),
                                "vbox-muted");
    gtk_box_pack_start(GTK_BOX(row), k_lbl, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(row), v_lbl, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 2);
}

void gd_vbox_refresh_sysinfo(GtkDisplayState *s)
{
    g_autofree char *ram_str = NULL;
    g_autofree char *cpu_str = NULL;
    g_autofree char *net_str = NULL;
    const char *machine_name = _("Unknown");
    const char *accel_name = current_accel_name();
    const char *disp_str = "GTK3";
    NetClientState *nc;
    int net_count = 0;

    if (!s->sysinfo_box) {
        return;
    }

    gd_vbox_clear_container(s->sysinfo_box);

    if (current_machine) {
        MachineClass *mc = MACHINE_GET_CLASS(current_machine);
        if (mc && mc->name) {
            machine_name = mc->name;
        }
        cpu_str = g_strdup_printf("%u (max %u)",
                                  current_machine->smp.cpus,
                                  current_machine->smp.max_cpus);
        if (current_machine->ram_size >= GiB) {
            ram_str = g_strdup_printf("%.2f GiB",
                                      (double)current_machine->ram_size / GiB);
        } else {
            ram_str = g_strdup_printf("%" PRIu64 " MiB",
                                      (uint64_t)(current_machine->ram_size / MiB));
        }
    } else {
        cpu_str = g_strdup("-");
        ram_str = g_strdup("-");
    }

#ifdef CONFIG_OPENGL
    if (s->opts && s->opts->has_gl && s->opts->gl != DISPLAY_GL_MODE_OFF) {
        disp_str = "GTK3 (OpenGL)";
    }
#endif

    QTAILQ_FOREACH(nc, &net_clients, next) {
        if (nc->info->type == NET_CLIENT_DRIVER_NIC) {
            net_count++;
        }
    }
    net_str = g_strdup_printf("%d NIC(s)", net_count);

    gd_vbox_add_sysinfo_row(s->sysinfo_box, _("VM Name"),
                            qemu_name ? qemu_name : _("(unnamed)"));
    gd_vbox_add_sysinfo_row(s->sysinfo_box, _("Machine"), machine_name);
    gd_vbox_add_sysinfo_row(s->sysinfo_box, _("vCPUs"), cpu_str);
    gd_vbox_add_sysinfo_row(s->sysinfo_box, _("Memory"), ram_str);
    gd_vbox_add_sysinfo_row(s->sysinfo_box, _("Accelerator"),
                            accel_name ? accel_name : _("Unknown"));
    gd_vbox_add_sysinfo_row(s->sysinfo_box, _("Display"), disp_str);
    gd_vbox_add_sysinfo_row(s->sysinfo_box, _("Network"), net_str);

    gtk_widget_show_all(s->sysinfo_box);
}

GtkWidget *gd_vbox_create_sidebar(GtkDisplayState *s)
{
    GtkWidget *revealer = gtk_revealer_new();
    GtkWidget *sidebar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *switcher = gtk_stack_switcher_new();
    GtkWidget *stack = gtk_stack_new();

    /* Consoles page */
    GtkWidget *con_page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *con_scroll = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget *btn_untab = gtk_button_new_with_label(_("Detach Current Console"));

    /* Devices page */
    GtkWidget *dev_page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *dev_scroll = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget *btn_dev_refresh = gtk_button_new_with_label(_("Refresh Devices"));

    /* Snapshots page */
    GtkWidget *snap_page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *snap_actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *snap_scroll = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget *btn_take = gtk_button_new_with_label(_("Take"));
    GtkWidget *btn_restore = gtk_button_new_with_label(_("Restore"));
    GtkWidget *btn_del = gtk_button_new_with_label(_("Delete"));
    GtkWidget *btn_snap_ref = gtk_button_new_from_icon_name(
        "view-refresh-symbolic", GTK_ICON_SIZE_BUTTON);

    /* System Summary page */
    GtkWidget *sys_scroll = gtk_scrolled_window_new(NULL, NULL);

    s->sidebar_revealer = revealer;
    s->sidebar_stack = stack;
    s->sidebar_visible = FALSE;

    gtk_revealer_set_transition_type(GTK_REVEALER(revealer),
                                     GTK_REVEALER_TRANSITION_TYPE_SLIDE_RIGHT);
    gtk_revealer_set_reveal_child(GTK_REVEALER(revealer), FALSE);

    gtk_widget_set_size_request(sidebar, 280, -1);
    gtk_style_context_add_class(gtk_widget_get_style_context(sidebar),
                                "vbox-sidebar");

    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher),
                                 GTK_STACK(stack));
    gtk_style_context_add_class(gtk_widget_get_style_context(switcher),
                                "vbox-sidebar-header");
    gtk_box_pack_start(GTK_BOX(sidebar), switcher, FALSE, FALSE, 0);

    /* Consoles */
    s->consoles_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_container_set_border_width(GTK_CONTAINER(con_page), 6);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(con_scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(con_scroll), s->consoles_list);
    gtk_box_pack_start(GTK_BOX(con_page), con_scroll, TRUE, TRUE, 0);
    g_signal_connect(btn_untab, "clicked",
                     G_CALLBACK(on_console_untabify_clicked), s);
    gtk_box_pack_end(GTK_BOX(con_page), btn_untab, FALSE, FALSE, 0);
    gtk_stack_add_titled(GTK_STACK(stack), con_page, "consoles", _("Consoles"));

    /* Devices */
    s->devices_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(dev_page), 6);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(dev_scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(dev_scroll), s->devices_list);
    gtk_box_pack_start(GTK_BOX(dev_page), dev_scroll, TRUE, TRUE, 0);
    g_signal_connect(btn_dev_refresh, "clicked",
                     G_CALLBACK(on_devices_refresh_clicked), s);
    gtk_box_pack_end(GTK_BOX(dev_page), btn_dev_refresh, FALSE, FALSE, 0);
    gtk_stack_add_titled(GTK_STACK(stack), dev_page, "devices", _("Devices"));

    /* Snapshots */
    s->snapshots_list = gtk_list_box_new();
    gtk_container_set_border_width(GTK_CONTAINER(snap_page), 6);
    g_signal_connect(btn_take, "clicked",
                     G_CALLBACK(on_snap_take_clicked), s);
    g_signal_connect(btn_restore, "clicked",
                     G_CALLBACK(on_snap_restore_clicked), s);
    g_signal_connect(btn_del, "clicked",
                     G_CALLBACK(on_snap_delete_clicked), s);
    g_signal_connect(btn_snap_ref, "clicked",
                     G_CALLBACK(on_snap_refresh_clicked), s);
    gtk_box_pack_start(GTK_BOX(snap_actions), btn_take, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(snap_actions), btn_restore, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(snap_actions), btn_del, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(snap_actions), btn_snap_ref, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(snap_page), snap_actions, FALSE, FALSE, 0);

    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(snap_scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    g_signal_connect(s->snapshots_list, "row-selected",
                     G_CALLBACK(on_snapshot_row_selected), s);
    gtk_container_add(GTK_CONTAINER(snap_scroll), s->snapshots_list);
    gtk_box_pack_start(GTK_BOX(snap_page), snap_scroll, TRUE, TRUE, 0);
    gtk_stack_add_titled(GTK_STACK(stack), snap_page,
                         "snapshots", _("Snapshots"));

    /* System Summary */
    s->sysinfo_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(s->sysinfo_box), 10);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sys_scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sys_scroll), s->sysinfo_box);
    gtk_stack_add_titled(GTK_STACK(stack), sys_scroll, "sysinfo", _("System"));

    gtk_box_pack_start(GTK_BOX(sidebar), stack, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(revealer), sidebar);

    return revealer;
}

/* Bottom Status Bar */

static GtkWidget *gd_vbox_make_status_label(const char *initial_text)
{
    GtkWidget *lbl = gtk_label_new(initial_text);
    gtk_style_context_add_class(gtk_widget_get_style_context(lbl),
                                "vbox-status-item");
    return lbl;
}

GtkWidget *gd_vbox_create_statusbar(GtkDisplayState *s)
{
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);

    s->status_bar = bar;
    gtk_style_context_add_class(gtk_widget_get_style_context(bar),
                                "vbox-statusbar");

    s->status_iso_label = gd_vbox_make_status_label(_("CD: Empty"));
    s->status_net_label = gd_vbox_make_status_label(_("Net: 0"));
    s->status_res_label = gd_vbox_make_status_label(_("Res: -"));
    s->status_grab_label = gd_vbox_make_status_label(
        _("Input: Released (Ctrl+Alt+G)"));
    s->status_state_label = gd_vbox_make_status_label(_("State: Running"));

    gtk_box_pack_start(GTK_BOX(bar), s->status_iso_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar),
                       gtk_separator_new(GTK_ORIENTATION_VERTICAL),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), s->status_net_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar),
                       gtk_separator_new(GTK_ORIENTATION_VERTICAL),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), s->status_res_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), spacer, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(bar), s->status_grab_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar),
                       gtk_separator_new(GTK_ORIENTATION_VERTICAL),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), s->status_state_label, FALSE, FALSE, 0);

    return bar;
}

void gd_vbox_update_status(GtkDisplayState *s)
{
    RunState state = runstate_get();
    const char *badge_class = NULL;
    const char *state_text = gd_vbox_runstate_label(state, &badge_class);
    VirtualConsole *vc = gd_vbox_current_vc(s);
    BlockInfoList *block_list;
    BlockInfoList *info;
    NetClientState *nc;
    int nic_count = 0;
    g_autofree char *iso_text = NULL;
    g_autofree char *net_text = NULL;
    g_autofree char *res_text = NULL;
    g_autofree char *state_full = NULL;
    bool grabbed;

    if (!s->vbox_toolbar || !s->status_bar) {
        return;
    }

    /* Toolbar badge & Pause/Resume button */
    if (s->toolbar_state_badge) {
        GtkStyleContext *ctx =
            gtk_widget_get_style_context(s->toolbar_state_badge);
        gtk_style_context_remove_class(ctx, "vbox-badge-running");
        gtk_style_context_remove_class(ctx, "vbox-badge-paused");
        gtk_style_context_remove_class(ctx, "vbox-badge-stopped");
        if (badge_class) {
            gtk_style_context_add_class(ctx, badge_class);
        }
        gtk_label_set_text(GTK_LABEL(s->toolbar_state_badge), state_text);
    }
    gd_vbox_update_pause_btn(s, state);

    /* Status bar: RunState */
    state_full = g_strdup_printf(_("State: %s"), state_text);
    gtk_label_set_text(GTK_LABEL(s->status_state_label), state_full);

    /* Status bar: Grab + Ctrl+Alt+G hint */
    grabbed = (s->ptr_owner != NULL || s->kbd_owner != NULL);
    gtk_label_set_text(
        GTK_LABEL(s->status_grab_label),
        grabbed ? _("Input: Grabbed (Ctrl+Alt+G)") :
                  _("Input: Released (Ctrl+Alt+G)"));

    /* Status bar: Guest Resolution */
    if (vc && vc->type == GD_VC_GFX && vc->gfx.ds) {
        res_text = g_strdup_printf("%dx%d",
                                   surface_width(vc->gfx.ds),
                                   surface_height(vc->gfx.ds));
    } else if (vc && vc->type == GD_VC_VTE) {
        res_text = g_strdup(_("Terminal"));
    } else {
        res_text = g_strdup("-");
    }
    gtk_label_set_text(GTK_LABEL(s->status_res_label), res_text);

    /* Status bar: Network */
    QTAILQ_FOREACH(nc, &net_clients, next) {
        if (nc->info->type == NET_CLIENT_DRIVER_NIC) {
            nic_count++;
        }
    }
    net_text = g_strdup_printf(_("Net: %d NIC"), nic_count);
    gtk_label_set_text(GTK_LABEL(s->status_net_label), net_text);

    /* Status bar: CD/ISO */
    block_list = qmp_query_block(false, false, NULL);
    for (info = block_list; info != NULL; info = info->next) {
        if (info->value->removable) {
            if (info->value->inserted && info->value->inserted->file) {
                g_autofree char *base =
                    g_path_get_basename(info->value->inserted->file);
                iso_text = g_strdup_printf(_("CD: %s"), base);
            } else {
                iso_text = g_strdup(_("CD: Empty"));
            }
            break;
        }
    }
    qapi_free_BlockInfoList(block_list);
    gtk_label_set_text(GTK_LABEL(s->status_iso_label),
                       iso_text ? iso_text : _("CD: None"));

    /* Sync View/Input popover controls without re-triggering callbacks */
    s->vbox_syncing_ui = true;
    if (s->pop_grab_check && s->grab_item) {
        gtk_toggle_button_set_active(
            GTK_TOGGLE_BUTTON(s->pop_grab_check),
            gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(s->grab_item)));
        gtk_widget_set_sensitive(s->pop_grab_check,
                                 gtk_widget_get_sensitive(s->grab_item));
    }
    if (s->pop_zoom_fit_check && s->zoom_fit_item) {
        gtk_toggle_button_set_active(
            GTK_TOGGLE_BUTTON(s->pop_zoom_fit_check),
            gtk_check_menu_item_get_active(
                GTK_CHECK_MENU_ITEM(s->zoom_fit_item)));
    }
    if (s->pop_menubar_check && s->show_menubar_item) {
        gtk_toggle_button_set_active(
            GTK_TOGGLE_BUTTON(s->pop_menubar_check),
            gtk_check_menu_item_get_active(
                GTK_CHECK_MENU_ITEM(s->show_menubar_item)));
    }
#ifdef CONFIG_VTE
    if (s->pop_copy_btn && s->copy_item) {
        gtk_widget_set_sensitive(s->pop_copy_btn,
                                 vc && vc->type == GD_VC_VTE);
    }
#endif
    s->vbox_syncing_ui = false;
}
