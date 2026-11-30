#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/extensions/shape.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

#include "sayori_sprite.h"

#define NVAR 4
#define FRAME_MS 16

static const double VAR_SX[NVAR] = {1.00, 0.94, 1.08, 0.98};
static const double VAR_SY[NVAR] = {1.00, 1.10, 0.88, 1.03};

typedef enum { ST_IDLE, ST_WALK, ST_AIR, ST_LAND, ST_DRAG } State;

typedef struct {
    GdkPixbuf *pb;
    int dx, dy;
    XRectangle *rects;
    int nrects;
} Variant;

typedef struct {
    GtkWidget *win;
    double x, y, vy, phase, life, maxlife;
} Heart;

typedef struct {
    double gravity, air_drag, ground_friction;
    double bounce_floor, bounce_wall, bounce_ceil;
    double max_vx, max_vy;
    double jump_force, throw_mult, drag_ease, walk_speed;
    double poke_up, poke_horiz, dbl_up;
    double kb_accel;
    int idle_min, idle_max, follow_dist;
    int reveal_every, bubble_hold, hearts_max;
    gboolean hearts_enabled, shadow_enabled, auto_actions, speech_enabled;
    double shadow_opacity;
    gboolean always_on_top;
    double scale;
} Config;

typedef struct SettingsUI SettingsUI;

typedef struct {
    GtkWidget *win, *shadow, *bubble, *pet_menu, *settings_dialog;
    GtkStatusIcon *tray;
    GRand *rng;

    Config cfg;
    GList *phrases;

    GdkPixbuf *base_r, *base_l;
    Variant var[2][NVAR];
    int W, H, feet_offset;
    double ground_win_y;
    int facing, vi, applied_facing, applied_vi;

    double win_x, win_y;
    double vx, vy;
    double tgt_x, tgt_y;
    State st;
    int state_timer, land_timer;
    double walk_target;
    long tick, bob;

    gboolean dragging, drag_moved;
    int grab_dx, grab_dy, press_root_x, press_root_y;
    double drag_vx, drag_vy, last_mx, last_my;
    gint64 last_motion_us;

    gboolean follow, kb_mode, key_left, key_right, composited;

    char full_text[512];
    int full_chars, reveal, bubble_timer, bubble_w, bubble_h;
    gboolean bubble_visible;

    GList *hearts;
    int heart_count;

    int shadow_size_w, shadow_size_h;
    double shadow_op;

    int wa_x, wa_y, wa_w, wa_h;
    int last_wx, last_wy;

    SettingsUI *sui;
} Pet;

struct SettingsUI {
    Pet *p;
    GtkWidget *dialog;
    GtkWidget *sp_gravity, *sp_air_drag, *sp_friction;
    GtkWidget *sp_bf, *sp_bw, *sp_bc;
    GtkWidget *sp_maxvx, *sp_maxvy, *sp_jump, *sp_throw, *sp_ease, *sp_walk;
    GtkWidget *sp_poke, *sp_pokeh, *sp_dbl;
    GtkWidget *sp_idlemin, *sp_idlemax, *sp_followdist;
    GtkWidget *sp_reveal, *sp_hold, *sp_heartsmax;
    GtkWidget *chk_hearts, *chk_shadow, *sp_shadowop, *chk_auto;
    GtkWidget *sp_kbaccel, *chk_kb, *chk_follow;
    GtkWidget *sp_scale, *chk_on_top;
    GtkWidget *chk_speech;
    GtkWidget *phrases_view;
    GtkListStore *phrases_store;
    GtkWidget *phrases_text;
    gboolean updating_text;
};

static Pet P;

static int clampi(int v, int lo, int hi) { if (v < lo) return lo; if (v > hi) return hi; return v; }
static double clampd(double v, double lo, double hi) { if (v < lo) return lo; if (v > hi) return hi; return v; }
static double rnd(double a, double b) { return a + (b - a) * g_rand_double(P.rng); }

static void config_defaults(Config *c)
{
    c->gravity = 0.55; c->air_drag = 0.999; c->ground_friction = 0.80;
    c->bounce_floor = 0.50; c->bounce_wall = 0.62; c->bounce_ceil = 0.45;
    c->max_vx = 24.0; c->max_vy = 28.0;
    c->jump_force = 10.5; c->throw_mult = 1.0; c->drag_ease = 0.55; c->walk_speed = 2.6;
    c->poke_up = 7.5; c->poke_horiz = 6.0; c->dbl_up = 13.0;
    c->kb_accel = 0.75;
    c->idle_min = 50; c->idle_max = 150; c->follow_dist = 55;
    c->reveal_every = 2; c->bubble_hold = 150; c->hearts_max = 16;
    c->hearts_enabled = TRUE; c->shadow_enabled = TRUE; c->auto_actions = TRUE; c->speech_enabled = TRUE;
    c->shadow_opacity = 1.0;
    c->always_on_top = TRUE;
    c->scale = 1.0;
}

static void phrases_default(Pet *p)
{
    if (p->phrases) { g_list_free_full(p->phrases, g_free); p->phrases = NULL; }
    const char *def[] = {
        "Хе-хе~ Привет!", "Не забудь отдохнуть, ладно?", "Ты сегодня просто молодец!",
        "Может, сделаем перерыв?", "Как делишки?", "Я тут просто гуляю~",
        "Обнимашки?", "Не грусти, всё получится!", "Я рядышком, если что.",
        "Поэзия — это здорово!", "Пойдём погуляем вместе?", "Хочешь конфетку?",
        "Улыбнись, и день станет лучше!", "Я тебя не отвлекаю?", "Ты лучший!",
        "Ммм, вкусняшки...",
    };
    for (size_t i = 0; i < sizeof(def) / sizeof(def[0]); i++)
        p->phrases = g_list_append(p->phrases, g_strdup(def[i]));
}

static char *config_path(void)
{
    return g_build_filename(g_get_user_config_dir(), "sayori-pet", "settings.ini", NULL);
}

static void config_save(Pet *p)
{
    GKeyFile *k = g_key_file_new();
    Config *c = &p->cfg;
    g_key_file_set_double(k, "physics", "gravity", c->gravity);
    g_key_file_set_double(k, "physics", "air_drag", c->air_drag);
    g_key_file_set_double(k, "physics", "ground_friction", c->ground_friction);
    g_key_file_set_double(k, "physics", "bounce_floor", c->bounce_floor);
    g_key_file_set_double(k, "physics", "bounce_wall", c->bounce_wall);
    g_key_file_set_double(k, "physics", "bounce_ceil", c->bounce_ceil);
    g_key_file_set_double(k, "physics", "max_vx", c->max_vx);
    g_key_file_set_double(k, "physics", "max_vy", c->max_vy);
    g_key_file_set_double(k, "physics", "jump_force", c->jump_force);
    g_key_file_set_double(k, "physics", "throw_mult", c->throw_mult);
    g_key_file_set_double(k, "physics", "drag_ease", c->drag_ease);
    g_key_file_set_double(k, "physics", "walk_speed", c->walk_speed);
    g_key_file_set_double(k, "physics", "poke_up", c->poke_up);
    g_key_file_set_double(k, "physics", "poke_horiz", c->poke_horiz);
    g_key_file_set_double(k, "physics", "dbl_up", c->dbl_up);
    g_key_file_set_double(k, "controls", "kb_accel", c->kb_accel);
    g_key_file_set_integer(k, "behavior", "idle_min", c->idle_min);
    g_key_file_set_integer(k, "behavior", "idle_max", c->idle_max);
    g_key_file_set_integer(k, "behavior", "follow_dist", c->follow_dist);
    g_key_file_set_integer(k, "behavior", "reveal_every", c->reveal_every);
    g_key_file_set_integer(k, "behavior", "bubble_hold", c->bubble_hold);
    g_key_file_set_integer(k, "behavior", "hearts_max", c->hearts_max);
    g_key_file_set_boolean(k, "behavior", "hearts_enabled", c->hearts_enabled);
    g_key_file_set_boolean(k, "behavior", "shadow_enabled", c->shadow_enabled);
    g_key_file_set_boolean(k, "behavior", "auto_actions", c->auto_actions);
    g_key_file_set_double(k, "behavior", "shadow_opacity", c->shadow_opacity);
    g_key_file_set_boolean(k, "appearance", "always_on_top", c->always_on_top);
    g_key_file_set_double(k, "appearance", "scale", c->scale);
    g_key_file_set_boolean(k, "controls", "kb_mode", p->kb_mode);
    g_key_file_set_boolean(k, "controls", "follow", p->follow);
    g_key_file_set_boolean(k, "dialogue", "speech_enabled", c->speech_enabled);

    if (p->phrases) {
        GPtrArray *arr = g_ptr_array_new();
        for (GList *it = p->phrases; it; it = it->next)
            g_ptr_array_add(arr, it->data);
        g_key_file_set_string_list(k, "dialogue", "phrases",
                                   (const gchar *const *)arr->pdata, arr->len);
        g_ptr_array_free(arr, TRUE);
    }

    char *dir = g_build_filename(g_get_user_config_dir(), "sayori-pet", NULL);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    char *path = config_path();
    char *data = g_key_file_to_data(k, NULL, NULL);
    g_file_set_contents(path, data, -1, NULL);
    g_free(data);
    g_free(path);
    g_key_file_free(k);
}

static void config_load(Pet *p)
{
    config_defaults(&p->cfg);
    phrases_default(p);
    p->follow = FALSE;
    p->kb_mode = FALSE;

    char *path = config_path();
    GKeyFile *k = g_key_file_new();
    if (g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL)) {
        Config *c = &p->cfg;
#define GD(g, key, var) if (g_key_file_has_key(k, g, key, NULL)) var = g_key_file_get_double(k, g, key, NULL)
#define GI(g, key, var) if (g_key_file_has_key(k, g, key, NULL)) var = g_key_file_get_integer(k, g, key, NULL)
#define GB(g, key, var) if (g_key_file_has_key(k, g, key, NULL)) var = g_key_file_get_boolean(k, g, key, NULL)
        GD("physics", "gravity", c->gravity);
        GD("physics", "air_drag", c->air_drag);
        GD("physics", "ground_friction", c->ground_friction);
        GD("physics", "bounce_floor", c->bounce_floor);
        GD("physics", "bounce_wall", c->bounce_wall);
        GD("physics", "bounce_ceil", c->bounce_ceil);
        GD("physics", "max_vx", c->max_vx);
        GD("physics", "max_vy", c->max_vy);
        GD("physics", "jump_force", c->jump_force);
        GD("physics", "throw_mult", c->throw_mult);
        GD("physics", "drag_ease", c->drag_ease);
        GD("physics", "walk_speed", c->walk_speed);
        GD("physics", "poke_up", c->poke_up);
        GD("physics", "poke_horiz", c->poke_horiz);
        GD("physics", "dbl_up", c->dbl_up);
        GD("controls", "kb_accel", c->kb_accel);
        GI("behavior", "idle_min", c->idle_min);
        GI("behavior", "idle_max", c->idle_max);
        GI("behavior", "follow_dist", c->follow_dist);
        GI("behavior", "reveal_every", c->reveal_every);
        GI("behavior", "bubble_hold", c->bubble_hold);
        GI("behavior", "hearts_max", c->hearts_max);
        GB("behavior", "hearts_enabled", c->hearts_enabled);
        GB("behavior", "shadow_enabled", c->shadow_enabled);
        GB("behavior", "auto_actions", c->auto_actions);
        GD("behavior", "shadow_opacity", c->shadow_opacity);
        GB("appearance", "always_on_top", c->always_on_top);
        GD("appearance", "scale", c->scale);
        GB("controls", "kb_mode", p->kb_mode);
        GB("controls", "follow", p->follow);
        GB("dialogue", "speech_enabled", c->speech_enabled);
#undef GD
#undef GI
#undef GB
        gsize n = 0;
        gchar **ph = g_key_file_get_string_list(k, "dialogue", "phrases", &n, NULL);
        if (ph) {
            if (n > 0) {
                g_list_free_full(p->phrases, g_free);
                p->phrases = NULL;
                for (gsize i = 0; i < n; i++)
                    if (ph[i] && ph[i][0])
                        p->phrases = g_list_append(p->phrases, g_strdup(ph[i]));
            }
            g_strfreev(ph);
        }
    }
    if (!p->phrases) phrases_default(p);
    if (p->cfg.scale < 0.4) p->cfg.scale = 0.4;
    if (p->cfg.scale > 2.0) p->cfg.scale = 2.0;
    if (p->cfg.idle_max < p->cfg.idle_min) p->cfg.idle_max = p->cfg.idle_min;
    g_key_file_free(k);
    g_free(path);
}

static GdkPixbuf *pixbuf_from_rgba(const unsigned char *data, int w, int h)
{
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, w, h);
    int stride = gdk_pixbuf_get_rowstride(pb);
    guchar *px = gdk_pixbuf_get_pixels(pb);
    for (int y = 0; y < h; y++)
        memcpy(px + (size_t)y * stride, data + (size_t)y * w * 4, (size_t)w * 4);
    return pb;
}

static XRectangle *pixbuf_input_rects(GdkPixbuf *pb, int ox, int oy, int *out_n)
{
    int w = gdk_pixbuf_get_width(pb), h = gdk_pixbuf_get_height(pb);
    int stride = gdk_pixbuf_get_rowstride(pb), nch = gdk_pixbuf_get_n_channels(pb);
    guchar *px = gdk_pixbuf_get_pixels(pb);
    size_t cap = 1024, n = 0;
    XRectangle *r = g_new0(XRectangle, cap);
    for (int y = 0; y < h; y++) {
        int run = -1;
        for (int x = 0; x <= w; x++) {
            gboolean op = FALSE;
            if (x < w && nch >= 4)
                op = px[(size_t)y * stride + (size_t)x * nch + 3] > 70;
            if (op && run < 0) run = x;
            else if (!op && run >= 0) {
                if (n >= cap) { cap *= 2; r = g_renew(XRectangle, r, cap); }
                r[n].x = (short)(ox + run);
                r[n].y = (short)(oy + y);
                r[n].width = (unsigned short)(x - run);
                r[n].height = 1;
                n++;
                run = -1;
            }
        }
    }
    *out_n = (int)n;
    return r;
}

static void set_shape_rects(GtkWidget *w, int kind, XRectangle *rects, int n)
{
    GdkWindow *gw = gtk_widget_get_window(w);
    if (!gw || !GDK_IS_X11_WINDOW(gw)) return;
    Display *dpy = GDK_WINDOW_XDISPLAY(gw);
    Window xw = GDK_WINDOW_XID(gw);
    XShapeCombineRectangles(dpy, xw, kind, 0, 0, rects, n, ShapeSet, Unsorted);
}

static void set_input_shape(GtkWidget *w, XRectangle *rects, int n) { set_shape_rects(w, ShapeInput, rects, n); }
static void set_bounding_shape(GtkWidget *w, XRectangle *rects, int n) { set_shape_rects(w, ShapeBounding, rects, n); }

static void apply_transparent_css(GtkWidget *w)
{
    gtk_widget_set_app_paintable(w, TRUE);
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, "window { background-color: transparent; }", -1, NULL);
    gtk_style_context_add_provider(gtk_widget_get_style_context(w),
                                   GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_USER);
    g_object_unref(css);
}

static void style_overlay(GtkWidget *w)
{
    gtk_window_set_decorated(GTK_WINDOW(w), FALSE);
    gtk_window_set_keep_above(GTK_WINDOW(w), TRUE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(w), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(w), TRUE);
    gtk_window_set_accept_focus(GTK_WINDOW(w), FALSE);
    gtk_window_set_focus_on_map(GTK_WINDOW(w), FALSE);
    gtk_window_set_type_hint(GTK_WINDOW(w), GDK_WINDOW_TYPE_HINT_TOOLTIP);
    apply_transparent_css(w);
}

static void on_overlay_realize(GtkWidget *w, gpointer data) { (void)data; set_input_shape(w, NULL, 0); }

static void pet_apply_variant(Pet *p)
{
    Variant *v = &p->var[p->facing][p->vi];
    set_input_shape(p->win, v->rects, v->nrects);
    if (!p->composited) set_bounding_shape(p->win, v->rects, v->nrects);
    gtk_widget_queue_draw(p->win);
}

static gboolean pet_draw(GtkWidget *w, cairo_t *cr, gpointer data)
{
    (void)w;
    Pet *p = data;
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    Variant *v = &p->var[p->facing][p->vi];
    gdk_cairo_set_source_pixbuf(cr, v->pb, v->dx, v->dy);
    cairo_paint(cr);
    return FALSE;
}

static void pet_realize(GtkWidget *w, gpointer data) { (void)w; pet_apply_variant(data); }

static void get_cursor(int *sx, int *sy)
{
    GdkSeat *seat = gdk_display_get_default_seat(gdk_display_get_default());
    GdkDevice *ptr = seat ? gdk_seat_get_pointer(seat) : NULL;
    *sx = 0; *sy = 0;
    if (ptr) gdk_device_get_position(ptr, NULL, sx, sy);
}

static void say_random(Pet *p);
static void spawn_hearts(Pet *p, int n);
static void refresh_tray_icon(Pet *p);

static gboolean grounded(Pet *p)
{
    return (p->st == ST_IDLE || p->st == ST_WALK || p->st == ST_LAND) &&
           p->win_y >= p->ground_win_y - 1.0;
}

static void land(Pet *p, double impact)
{
    p->win_y = p->ground_win_y;
    p->vy = 0;
    p->land_timer = clampi((int)(impact * 1.4), 4, 16);
    p->st = ST_LAND;
    if (impact > 5.0) spawn_hearts(p, 2);
}

static void select_variant(Pet *p)
{
    int vi = 0;
    if (p->st == ST_AIR) {
        if (p->vy < -7.0) vi = 1;
        else if (p->vy > 7.0) vi = 3;
    } else if (p->st == ST_LAND) {
        vi = (p->land_timer > 5) ? 2 : 3;
    }
    if (p->facing != p->applied_facing || vi != p->applied_vi) {
        p->vi = vi;
        p->applied_facing = p->facing;
        p->applied_vi = vi;
        pet_apply_variant(p);
    }
}

static void rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r)
{
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -G_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
    cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
    cairo_close_path(cr);
}

static gboolean bubble_draw(GtkWidget *w, cairo_t *cr, gpointer data)
{
    (void)w;
    Pet *p = data;
    GtkAllocation a;
    gtk_widget_get_allocation(p->bubble, &a);
    double pad = 12, radius = 12, tail = 11;
    double bw = a.width - 2, bh = a.height - tail - 2, x = 1, y = 1;
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    double cx = a.width / 2.0;
    cairo_new_path(cr);
    cairo_move_to(cr, cx - 9, y + bh);
    cairo_line_to(cr, cx + 9, y + bh);
    cairo_line_to(cr, cx + 1, y + bh + tail);
    cairo_close_path(cr);
    cairo_set_source_rgba(cr, 1.0, 0.98, 0.92, 0.98);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 0.36, 0.24, 0.28, 1.0);
    cairo_set_line_width(cr, 2);
    cairo_stroke(cr);
    rounded_rect(cr, x, y, bw, bh, radius);
    cairo_set_source_rgba(cr, 1.0, 0.98, 0.92, 0.98);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 0.36, 0.24, 0.28, 1.0);
    cairo_set_line_width(cr, 2);
    cairo_stroke(cr);
    char *end = g_utf8_offset_to_pointer(p->full_text, p->reveal);
    gchar *shown = g_strndup(p->full_text, (gsize)(end - p->full_text));
    cairo_set_source_rgba(cr, 0.10, 0.06, 0.09, 1.0);
    PangoLayout *l = gtk_widget_create_pango_layout(p->bubble, NULL);
    pango_layout_set_width(l, (int)(bw - 2 * pad) * PANGO_SCALE);
    pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_text(l, shown, -1);
    cairo_move_to(cr, x + pad, y + pad);
    pango_cairo_show_layout(cr, l);
    g_object_unref(l);
    g_free(shown);
    return FALSE;
}

static void measure_text(Pet *p, const char *text, int *ow, int *oh)
{
    int pad = 12, maxw = 240;
    PangoLayout *l = gtk_widget_create_pango_layout(p->bubble, NULL);
    pango_layout_set_width(l, maxw * PANGO_SCALE);
    pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_text(l, text, -1);
    int tw, th;
    pango_layout_get_pixel_size(l, &tw, &th);
    if (tw > maxw) tw = maxw;
    *ow = tw + pad * 2;
    *oh = th + pad * 2;
    g_object_unref(l);
}

static void position_bubble(Pet *p)
{
    int bx = (int)(p->win_x + p->W / 2) - p->bubble_w / 2;
    bx = clampi(bx, p->wa_x + 4, p->wa_x + p->wa_w - p->bubble_w - 4);
    int by = (int)p->win_y - p->bubble_h + 10;
    by = clampi(by, p->wa_y + 4, p->wa_y + p->wa_h - p->bubble_h - 4);
    gtk_window_move(GTK_WINDOW(p->bubble), bx, by);
}

static void show_bubble(Pet *p, const char *text)
{
    g_strlcpy(p->full_text, text, sizeof(p->full_text));
    p->full_chars = g_utf8_strlen(p->full_text, -1);
    p->reveal = 0;
    p->bubble_timer = 0;
    int tw, th;
    measure_text(p, p->full_text, &tw, &th);
    p->bubble_w = tw + 2;
    p->bubble_h = th + 13;
    gtk_window_resize(GTK_WINDOW(p->bubble), p->bubble_w, p->bubble_h);
    gtk_widget_show_all(p->bubble);
    set_input_shape(p->bubble, NULL, 0);
    position_bubble(p);
    p->bubble_visible = TRUE;
    gtk_widget_queue_draw(p->bubble);
}

static void hide_bubble(Pet *p) { p->bubble_visible = FALSE; gtk_widget_hide(p->bubble); }

static gboolean shadow_draw(GtkWidget *w, cairo_t *cr, gpointer data)
{
    (void)w; (void)data;
    GtkAllocation a;
    gtk_widget_get_allocation(P.shadow, &a);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    double cx = a.width / 2.0, cy = a.height / 2.0;
    double rx = a.width / 2.0, ry = a.height / 2.0;
    for (int i = 6; i >= 0; i--) {
        double t = (double)i / 6.0;
        cairo_save(cr);
        cairo_translate(cr, cx, cy);
        cairo_scale(cr, rx * (0.35 + 0.65 * t), ry * (0.4 + 0.6 * t));
        cairo_arc(cr, 0, 0, 1.0, 0, 2 * G_PI);
        cairo_restore(cr);
        cairo_set_source_rgba(cr, 0, 0, 0, 0.06);
        cairo_fill(cr);
    }
    return FALSE;
}

static gboolean heart_draw(GtkWidget *w, cairo_t *cr, gpointer data)
{
    GtkAllocation a;
    gtk_widget_get_allocation(w, &a);
    (void)data;
    double W = a.width, H = a.height;
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_save(cr);
    cairo_translate(cr, W / 2.0, H / 2.0);
    cairo_scale(cr, W / 24.0, H / 24.0);
    cairo_translate(cr, -12, -12);
    cairo_new_path(cr);
    cairo_move_to(cr, 12, 20);
    cairo_curve_to(cr, 12, 20, 2, 13, 2, 7);
    cairo_curve_to(cr, 2, 3, 6, 1, 9, 3);
    cairo_curve_to(cr, 10.5, 4, 12, 6, 12, 6);
    cairo_curve_to(cr, 12, 6, 13.5, 4, 15, 3);
    cairo_curve_to(cr, 18, 1, 22, 3, 22, 7);
    cairo_curve_to(cr, 22, 13, 12, 20, 12, 20);
    cairo_close_path(cr);
    cairo_set_source_rgba(cr, 0.95, 0.35, 0.55, 0.95);
    cairo_fill(cr);
    cairo_restore(cr);
    return FALSE;
}

static void spawn_hearts(Pet *p, int n)
{
    if (!p->composited || !p->cfg.hearts_enabled) return;
    for (int i = 0; i < n && p->heart_count < p->cfg.hearts_max; i++) {
        Heart *h = g_new0(Heart, 1);
        int size = (int)g_rand_int_range(p->rng, 16, 26);
        h->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        style_overlay(h->win);
        gtk_window_set_keep_above(GTK_WINDOW(h->win), p->cfg.always_on_top);
        gtk_window_set_default_size(GTK_WINDOW(h->win), size, size);
        gtk_window_resize(GTK_WINDOW(h->win), size, size);
        gtk_window_set_opacity(GTK_WINDOW(h->win), 0.95);
        g_signal_connect(h->win, "draw", G_CALLBACK(heart_draw), NULL);
        g_signal_connect(h->win, "realize", G_CALLBACK(on_overlay_realize), NULL);
        h->x = p->win_x + p->W / 2 + g_rand_double_range(p->rng, -22, 22);
        h->y = p->win_y + 14 + g_rand_double_range(p->rng, -6, 6);
        h->vy = g_rand_double_range(p->rng, 1.4, 2.6);
        h->phase = g_rand_double_range(p->rng, 0, 6.28);
        h->maxlife = g_rand_double_range(p->rng, 55, 85);
        h->life = h->maxlife;
        gtk_widget_show_all(h->win);
        gtk_window_move(GTK_WINDOW(h->win), (int)h->x, (int)h->y);
        p->hearts = g_list_prepend(p->hearts, h);
        p->heart_count++;
    }
}

static void update_hearts(Pet *p)
{
    GList *it = p->hearts, *next;
    while (it) {
        Heart *h = it->data;
        next = it->next;
        h->life -= 1.0;
        h->y -= h->vy;
        h->phase += 0.12;
        h->x += sin(h->phase) * 0.8;
        if (h->life <= 0) {
            gtk_widget_destroy(h->win);
            p->hearts = g_list_delete_link(p->hearts, it);
            p->heart_count--;
            g_free(h);
        } else {
            double o = clampd(h->life / h->maxlife, 0.05, 0.95);
            gtk_window_set_opacity(GTK_WINDOW(h->win), o);
            gtk_window_move(GTK_WINDOW(h->win), (int)h->x, (int)h->y);
        }
        it = next;
    }
}

static void say_random(Pet *p)
{
    if (!p->cfg.speech_enabled || !p->phrases) return;
    int n = g_list_length(p->phrases);
    if (n <= 0) return;
    int idx = (int)g_rand_int_range(p->rng, 0, n);
    GList *it = g_list_nth(p->phrases, idx);
    if (it) show_bubble(p, it->data);
}

static void poke(Pet *p)
{
    p->vx = rnd(-p->cfg.poke_horiz, p->cfg.poke_horiz);
    p->vy = -rnd(p->cfg.poke_up * 0.7, p->cfg.poke_up);
    p->st = ST_AIR;
    say_random(p);
    spawn_hearts(p, 2);
}

static void pick_action(Pet *p)
{
    if (!p->cfg.auto_actions) { p->state_timer = 60; return; }
    int r = (int)g_rand_int_range(p->rng, 0, 100);
    if (p->follow) {
        if (r < 55) say_random(p);
        else if (r < 80) { p->vy = -p->cfg.jump_force; p->st = ST_AIR; }
        else { p->facing ^= 1; }
        return;
    }
    if (r < 42) {
        int margin = 30;
        int lo = p->wa_x + margin, hi = p->wa_x + p->wa_w - p->W - margin;
        if (hi < lo) hi = lo;
        p->walk_target = g_rand_int_range(p->rng, lo, hi + 1);
        p->st = ST_WALK;
    } else if (r < 64) {
        p->vy = -p->cfg.jump_force;
        p->st = ST_AIR;
    } else if (r < 80) {
        p->facing ^= 1;
        p->state_timer = (int)g_rand_int_range(p->rng, p->cfg.idle_min, p->cfg.idle_max + 1);
    } else {
        say_random(p);
    }
}

static void on_press(GtkWidget *w, GdkEventButton *ev, gpointer data);
static gboolean on_press_ev(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    on_press(w, ev, data);
    return TRUE;
}

static void on_press(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    (void)w;
    Pet *p = data;
    if (ev->type == GDK_2BUTTON_PRESS && ev->button == 1) {
        p->vx = rnd(-p->cfg.poke_horiz * 0.7, p->cfg.poke_horiz * 0.7);
        p->vy = -p->cfg.dbl_up;
        p->st = ST_AIR;
        spawn_hearts(p, 3);
        say_random(p);
        return;
    }
    if (ev->type != GDK_BUTTON_PRESS) return;
    if (ev->button == 3) {
        gtk_menu_popup_at_pointer(GTK_MENU(p->pet_menu), (GdkEvent *)ev);
        return;
    }
    if (ev->button == 1) {
        if (p->kb_mode) gtk_window_present(GTK_WINDOW(p->win));
        p->dragging = TRUE;
        p->drag_moved = FALSE;
        p->press_root_x = (int)ev->x_root;
        p->press_root_y = (int)ev->y_root;
        p->grab_dx = (int)ev->x_root - (int)p->win_x;
        p->grab_dy = (int)ev->y_root - (int)p->win_y;
        p->tgt_x = p->win_x;
        p->tgt_y = p->win_y;
        p->drag_vx = 0;
        p->drag_vy = 0;
        p->last_motion_us = 0;
        p->last_mx = ev->x_root;
        p->last_my = ev->y_root;
        p->vx = 0;
        p->vy = 0;
        p->st = ST_DRAG;
    }
}

static gboolean on_motion(GtkWidget *w, GdkEventMotion *ev, gpointer data)
{
    (void)w;
    Pet *p = data;
    if (!p->dragging) return FALSE;
    if (abs((int)ev->x_root - p->press_root_x) > 3 || abs((int)ev->y_root - p->press_root_y) > 3)
        p->drag_moved = TRUE;
    gint64 now = g_get_monotonic_time();
    if (p->last_motion_us) {
        double dtms = (now - p->last_motion_us) / 1000.0;
        if (dtms > 1.0 && dtms < 150.0) {
            double ivx = (ev->x_root - p->last_mx) / dtms * FRAME_MS;
            double ivy = (ev->y_root - p->last_my) / dtms * FRAME_MS;
            p->drag_vx = p->drag_vx * 0.55 + ivx * 0.45;
            p->drag_vy = p->drag_vy * 0.55 + ivy * 0.45;
        }
    }
    p->last_motion_us = now;
    p->last_mx = ev->x_root;
    p->last_my = ev->y_root;
    p->tgt_x = (double)ev->x_root - p->grab_dx;
    p->tgt_y = (double)ev->y_root - p->grab_dy;
    p->tgt_x = clampd(p->tgt_x, p->wa_x, p->wa_x + p->wa_w - p->W);
    p->tgt_y = clampd(p->tgt_y, p->wa_y, p->ground_win_y);
    return TRUE;
}

static gboolean on_release(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    (void)w;
    Pet *p = data;
    if (ev->button != 1 || !p->dragging) return FALSE;
    p->dragging = FALSE;
    if (!p->drag_moved) {
        poke(p);
    } else {
        p->vx = clampd(p->drag_vx * p->cfg.throw_mult, -p->cfg.max_vx, p->cfg.max_vx);
        p->vy = clampd(p->drag_vy * p->cfg.throw_mult, -p->cfg.max_vy, p->cfg.max_vy);
        p->win_x = clampd(p->tgt_x, p->wa_x, p->wa_x + p->wa_w - p->W);
        p->st = ST_AIR;
    }
    return TRUE;
}

static gboolean on_key_press(GtkWidget *w, GdkEventKey *ev, gpointer data)
{
    (void)w;
    Pet *p = data;
    if (!p->kb_mode) return FALSE;
    switch (ev->keyval) {
    case GDK_KEY_Left: case GDK_KEY_a: case GDK_KEY_A: p->key_left = TRUE; return TRUE;
    case GDK_KEY_Right: case GDK_KEY_d: case GDK_KEY_D: p->key_right = TRUE; return TRUE;
    case GDK_KEY_Up: case GDK_KEY_w: case GDK_KEY_W: case GDK_KEY_space:
        if (grounded(p)) { p->vy = -p->cfg.jump_force; p->st = ST_AIR; }
        return TRUE;
    case GDK_KEY_Down: case GDK_KEY_s: case GDK_KEY_S:
        if (p->st == ST_AIR) p->vy += 2.0;
        return TRUE;
    }
    return FALSE;
}

static gboolean on_key_release(GtkWidget *w, GdkEventKey *ev, gpointer data)
{
    (void)w;
    Pet *p = data;
    switch (ev->keyval) {
    case GDK_KEY_Left: case GDK_KEY_a: case GDK_KEY_A: p->key_left = FALSE; return TRUE;
    case GDK_KEY_Right: case GDK_KEY_d: case GDK_KEY_D: p->key_right = FALSE; return TRUE;
    }
    return FALSE;
}

static void ground_step(Pet *p)
{
    p->win_x += p->vx;
    p->vx *= p->cfg.ground_friction;
    if (fabs(p->vx) < 0.06) p->vx = 0;
    double left = p->wa_x, right = p->wa_x + p->wa_w - p->W;
    if (p->win_x < left) { p->win_x = left; if (p->vx < 0) p->vx = -p->vx * 0.3; }
    if (p->win_x > right) { p->win_x = right; if (p->vx > 0) p->vx = -p->vx * 0.3; }
    p->win_y = p->ground_win_y;
}

static void air_step(Pet *p)
{
    p->vy += p->cfg.gravity;
    p->vx *= p->cfg.air_drag;
    p->win_x += p->vx;
    p->win_y += p->vy;
    double left = p->wa_x, right = p->wa_x + p->wa_w - p->W;
    if (p->win_x < left) {
        p->win_x = left;
        if (p->vx < 0) { p->vx = -p->vx * p->cfg.bounce_wall; if (fabs(p->vx) > 3) spawn_hearts(p, 1); }
    }
    if (p->win_x > right) {
        p->win_x = right;
        if (p->vx > 0) { p->vx = -p->vx * p->cfg.bounce_wall; if (fabs(p->vx) > 3) spawn_hearts(p, 1); }
    }
    if (p->win_y < p->wa_y) {
        p->win_y = p->wa_y;
        if (p->vy < 0) p->vy = -p->vy * p->cfg.bounce_ceil;
    }
    if (p->win_y >= p->ground_win_y) {
        p->win_y = p->ground_win_y;
        if (p->vy > 2.2) {
            double imp = p->vy;
            p->vy = -p->vy * p->cfg.bounce_floor;
            if (fabs(p->vy) < 1.6) land(p, imp);
            else spawn_hearts(p, 1);
        } else {
            land(p, p->vy < 0 ? 0 : p->vy);
        }
    }
}

static gboolean frame_cb(gpointer data)
{
    Pet *p = data;
    p->tick++;

    if (p->kb_mode) {
        if (p->key_left && !p->key_right) p->vx -= p->cfg.kb_accel;
        else if (p->key_right && !p->key_left) p->vx += p->cfg.kb_accel;
        p->vx = clampd(p->vx, -p->cfg.max_vx, p->cfg.max_vx);
        if ((p->key_left || p->key_right) && p->st == ST_WALK) p->st = ST_IDLE;
    }

    if (p->st == ST_DRAG) {
        p->win_x += (p->tgt_x - p->win_x) * p->cfg.drag_ease;
        p->win_y += (p->tgt_y - p->win_y) * p->cfg.drag_ease;
        p->bob = 0;
        if (fabs(p->drag_vx) > 2.0) p->facing = p->drag_vx < 0 ? 1 : 0;
    } else if (p->st == ST_AIR) {
        air_step(p);
        if (fabs(p->vx) > 1.2) p->facing = p->vx < 0 ? 1 : 0;
    } else if (p->st == ST_LAND) {
        ground_step(p);
        if (--p->land_timer <= 0) { p->st = ST_IDLE; p->state_timer = (int)g_rand_int_range(p->rng, p->cfg.idle_min, p->cfg.idle_max + 1); }
    } else if (p->st == ST_WALK) {
        double dx = p->walk_target - p->win_x;
        int want = dx > 0 ? 0 : 1;
        if (want != p->facing) p->facing = want;
        if (fabs(dx) <= p->cfg.walk_speed) {
            p->win_x = clampd(p->walk_target, p->wa_x, p->wa_x + p->wa_w - p->W);
            p->vx = 0;
            p->st = ST_IDLE;
            p->state_timer = (int)g_rand_int_range(p->rng, p->cfg.idle_min, p->cfg.idle_max + 1);
        } else {
            p->win_x += (dx > 0 ? p->cfg.walk_speed : -p->cfg.walk_speed);
        }
        p->win_y = p->ground_win_y;
    } else {
        if (p->follow) {
            int cx, cy;
            get_cursor(&cx, &cy);
            (void)cy;
            double target = clampd((double)cx - p->W / 2.0, p->wa_x, p->wa_x + p->wa_w - p->W);
            double center = p->win_x + p->W / 2.0;
            if (fabs(center - cx) > p->cfg.follow_dist) {
                p->walk_target = target;
                if (p->st == ST_IDLE) p->st = ST_WALK;
            } else if (p->st == ST_WALK) {
                p->st = ST_IDLE;
                p->vx = 0;
                p->state_timer = (int)g_rand_int_range(p->rng, p->cfg.idle_min, p->cfg.idle_max + 1);
            }
        }
        p->bob = sin(p->tick * 0.08) * 1.3;
        ground_step(p);
        p->win_y = p->ground_win_y + p->bob;
        if (fabs(p->vx) > 1.2) p->facing = p->vx < 0 ? 1 : 0;
        if (!(p->kb_mode && (p->key_left || p->key_right))) {
            if (--p->state_timer <= 0) pick_action(p);
        }
    }

    select_variant(p);

    int wy = (int)lround(p->win_y);
    int wx = (int)lround(p->win_x);
    if (wx != p->last_wx || wy != p->last_wy) {
        gtk_window_move(GTK_WINDOW(p->win), wx, wy);
        p->last_wx = wx;
        p->last_wy = wy;
    }

    if (p->composited && p->cfg.shadow_enabled) {
        double height = p->ground_win_y - p->win_y;
        if (height < 0) height = 0;
        double scale = clampd(1.0 - height / 650.0, 0.32, 1.0);
        int bw = (int)(SPRITE_W * p->cfg.scale * 0.7), bh = 16;
        int sw = MAX(22, (int)lround(bw * scale));
        int sh = MAX(8, (int)lround(bh * scale));
        if (sw != p->shadow_size_w || sh != p->shadow_size_h) {
            gtk_window_resize(GTK_WINDOW(p->shadow), sw, sh);
            p->shadow_size_w = sw;
            p->shadow_size_h = sh;
        }
        int gx = (int)(p->win_x + p->W / 2.0 - sw / 2.0);
        int gy = (int)(p->ground_win_y + p->feet_offset - sh / 2 + 2);
        gtk_window_move(GTK_WINDOW(p->shadow), gx, gy);
        double op = clampd(scale * p->cfg.shadow_opacity, 0.0, 1.0);
        if (fabs(op - p->shadow_op) > 0.02) {
            gtk_window_set_opacity(GTK_WINDOW(p->shadow), op);
            p->shadow_op = op;
        }
        gtk_widget_show(p->shadow);
    } else {
        gtk_widget_hide(p->shadow);
    }

    if (p->bubble_visible) {
        if (p->reveal < p->full_chars) {
            if (p->tick % MAX(1, p->cfg.reveal_every) == 0) p->reveal++;
            if (p->reveal > p->full_chars) p->reveal = p->full_chars;
            gtk_widget_queue_draw(p->bubble);
        } else {
            p->bubble_timer++;
            if (p->bubble_timer > p->cfg.bubble_hold) hide_bubble(p);
        }
        position_bubble(p);
    }

    update_hearts(p);
    return G_SOURCE_CONTINUE;
}

static void refresh_tray_icon(Pet *p)
{
    if (!p->tray) return;
    GdkPixbuf *iconpb = gdk_pixbuf_scale_simple(p->var[0][0].pb, 22, 22, GDK_INTERP_BILINEAR);
    if (!iconpb) {
        int w = gdk_pixbuf_get_width(p->var[0][0].pb), h = gdk_pixbuf_get_height(p->var[0][0].pb);
        double s = 22.0 / (w > h ? w : h);
        iconpb = gdk_pixbuf_scale_simple(p->var[0][0].pb, MAX(1, (int)(w * s)), MAX(1, (int)(h * s)), GDK_INTERP_BILINEAR);
    }
    gtk_status_icon_set_from_pixbuf(p->tray, iconpb);
    g_object_unref(iconpb);
}

static void menu_talk(GtkMenuItem *mi, gpointer d) { (void)mi; say_random(d); }
static void menu_jump(GtkMenuItem *mi, gpointer d)
{
    (void)mi; Pet *p = d;
    if (grounded(p)) { p->vy = -p->cfg.jump_force; p->st = ST_AIR; }
}
static void menu_walk(GtkMenuItem *mi, gpointer d)
{
    (void)mi; Pet *p = d;
    int lo = p->wa_x + 30, hi = p->wa_x + p->wa_w - p->W - 30;
    if (hi < lo) hi = lo;
    p->walk_target = g_rand_int_range(p->rng, lo, hi + 1);
    p->st = ST_WALK;
}
static void menu_hide(GtkMenuItem *mi, gpointer d)
{
    (void)mi; Pet *p = d;
    gtk_widget_hide(p->win);
    gtk_widget_hide(p->shadow);
    hide_bubble(p);
}
static void menu_follow(GtkCheckMenuItem *mi, gpointer d) { Pet *p = d; p->follow = gtk_check_menu_item_get_active(mi); }
static void menu_kb(GtkCheckMenuItem *mi, gpointer d)
{
    Pet *p = d;
    p->kb_mode = gtk_check_menu_item_get_active(mi);
    gtk_window_set_accept_focus(GTK_WINDOW(p->win), p->kb_mode);
    gtk_window_set_focus_on_map(GTK_WINDOW(p->win), p->kb_mode);
    if (p->kb_mode) {
        gtk_window_present(GTK_WINDOW(p->win));
        show_bubble(p, "Управление: стрелки/WASD — ходьба, вверх/W/пробел — прыжок");
    }
}
static void menu_quit(GtkMenuItem *mi, gpointer d) { (void)mi; (void)d; gtk_main_quit(); }

static gboolean rebuild_variants(Pet *p);
static void open_settings(Pet *p);

static void menu_settings(GtkMenuItem *mi, gpointer d) { (void)mi; open_settings(d); }

static GtkWidget *build_menu(Pet *p)
{
    GtkWidget *m = gtk_menu_new(), *i;
    i = gtk_menu_item_new_with_label("Поговорить");
    g_signal_connect(i, "activate", G_CALLBACK(menu_talk), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_menu_item_new_with_label("Подбросить");
    g_signal_connect(i, "activate", G_CALLBACK(menu_jump), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_menu_item_new_with_label("Погулять");
    g_signal_connect(i, "activate", G_CALLBACK(menu_walk), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_check_menu_item_new_with_label("Следовать за мышью");
    g_signal_connect(i, "toggled", G_CALLBACK(menu_follow), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_check_menu_item_new_with_label("Управление с клавиатуры");
    g_signal_connect(i, "toggled", G_CALLBACK(menu_kb), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_menu_item_new_with_label("Настройки…");
    g_signal_connect(i, "activate", G_CALLBACK(menu_settings), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_separator_menu_item_new();
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_menu_item_new_with_label("Спрятать");
    g_signal_connect(i, "activate", G_CALLBACK(menu_hide), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_menu_item_new_with_label("Выход");
    g_signal_connect(i, "activate", G_CALLBACK(menu_quit), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    gtk_widget_show_all(m);
    return m;
}

static void tray_toggle(GtkMenuItem *mi, gpointer d)
{
    (void)mi; Pet *p = d;
    if (gtk_widget_get_visible(p->win)) menu_hide(NULL, p);
    else { gtk_widget_show(p->win); p->st = ST_IDLE; p->state_timer = 30; }
}
static void tray_quit(GtkMenuItem *mi, gpointer d) { (void)mi; (void)d; gtk_main_quit(); }
static void tray_follow(GtkCheckMenuItem *mi, gpointer d) { Pet *p = d; p->follow = gtk_check_menu_item_get_active(mi); }
static void tray_kb(GtkCheckMenuItem *mi, gpointer d) { menu_kb(mi, d); }
static void tray_settings(GtkMenuItem *mi, gpointer d) { (void)mi; open_settings(d); }

static void tray_popup(GtkStatusIcon *icon, guint button, guint time, gpointer d)
{
    (void)icon;
    Pet *p = d;
    GtkWidget *m = gtk_menu_new(), *i;
    i = gtk_menu_item_new_with_label("Показать / Скрыть");
    g_signal_connect(i, "activate", G_CALLBACK(tray_toggle), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_check_menu_item_new_with_label("Следовать за мышью");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(i), p->follow);
    g_signal_connect(i, "toggled", G_CALLBACK(tray_follow), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_check_menu_item_new_with_label("Управление с клавиатуры");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(i), p->kb_mode);
    g_signal_connect(i, "toggled", G_CALLBACK(tray_kb), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_menu_item_new_with_label("Настройки…");
    g_signal_connect(i, "activate", G_CALLBACK(tray_settings), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    i = gtk_menu_item_new_with_label("Выход");
    g_signal_connect(i, "activate", G_CALLBACK(tray_quit), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    gtk_widget_show_all(m);
    gtk_menu_popup(GTK_MENU(m), NULL, NULL, gtk_status_icon_position_menu, icon, button, time);
}

static gboolean on_delete(GtkWidget *w, GdkEvent *ev, gpointer d)
{
    (void)w; (void)ev; (void)d;
    gtk_main_quit();
    return TRUE;
}

static void free_variants(Pet *p)
{
    for (int f = 0; f < 2; f++)
        for (int v = 0; v < NVAR; v++) {
            if (p->var[f][v].pb) g_object_unref(p->var[f][v].pb);
            g_free(p->var[f][v].rects);
            p->var[f][v].pb = NULL;
            p->var[f][v].rects = NULL;
        }
}

static void build_variants(Pet *p)
{
    for (int f = 0; f < 2; f++) {
        GdkPixbuf *src = f ? p->base_l : p->base_r;
        for (int v = 0; v < NVAR; v++) {
            int pw = MAX(1, (int)lround(SPRITE_W * p->cfg.scale * VAR_SX[v]));
            int ph = MAX(1, (int)lround(SPRITE_H * p->cfg.scale * VAR_SY[v]));
            p->var[f][v].pb = gdk_pixbuf_scale_simple(src, pw, ph, GDK_INTERP_BILINEAR);
        }
    }
}

static void compute_layout(Pet *p)
{
    int maxpw = 0, maxph = 0;
    for (int f = 0; f < 2; f++)
        for (int v = 0; v < NVAR; v++) {
            int pw = gdk_pixbuf_get_width(p->var[f][v].pb);
            int ph = gdk_pixbuf_get_height(p->var[f][v].pb);
            if (pw > maxpw) maxpw = pw;
            if (ph > maxph) maxph = ph;
        }
    p->W = maxpw + 4;
    p->H = maxph + 2;
    p->feet_offset = p->H - 2;
    for (int f = 0; f < 2; f++)
        for (int v = 0; v < NVAR; v++) {
            Variant *vr = &p->var[f][v];
            int pw = gdk_pixbuf_get_width(vr->pb);
            int ph = gdk_pixbuf_get_height(vr->pb);
            vr->dx = (p->W - pw) / 2;
            vr->dy = p->H - 2 - ph;
            vr->rects = pixbuf_input_rects(vr->pb, vr->dx, vr->dy, &vr->nrects);
        }
}

static gboolean rebuild_variants(Pet *p)
{
    free_variants(p);
    build_variants(p);
    compute_layout(p);
    p->ground_win_y = p->wa_y + p->wa_h - 6 - p->feet_offset;
    p->win_x = clampd(p->win_x, p->wa_x, p->wa_x + p->wa_w - p->W);
    if (p->win_y > p->ground_win_y) p->win_y = p->ground_win_y;
    gtk_window_resize(GTK_WINDOW(p->win), p->W, p->H);
    p->applied_facing = -1;
    p->applied_vi = -1;
    select_variant(p);
    p->last_wx = p->last_wy = -1000000;
    p->shadow_size_w = p->shadow_size_h = -1;
    refresh_tray_icon(p);
    return FALSE;
}

static void ui_sync_text_from_store(SettingsUI *u)
{
    u->updating_text = TRUE;
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(u->phrases_text));
    GString *s = g_string_new("");
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(u->phrases_store), &it);
    while (ok) {
        gchar *val = NULL;
        gtk_tree_model_get(GTK_TREE_MODEL(u->phrases_store), &it, 0, &val, -1);
        if (val) { g_string_append(s, val); g_string_append_c(s, '\n'); g_free(val); }
        ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(u->phrases_store), &it);
    }
    gtk_text_buffer_set_text(buf, s->str, -1);
    g_string_free(s, TRUE);
    u->updating_text = FALSE;
}

static void ui_store_from_text(SettingsUI *u)
{
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(u->phrases_text));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    gchar *txt = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
    gtk_list_store_clear(u->phrases_store);
    char **lines = g_strsplit(txt ? txt : "", "\n", -1);
    for (int i = 0; lines && lines[i]; i++) {
        gchar *ln = g_strstrip(lines[i]);
        if (ln[0]) {
            GtkTreeIter it;
            gtk_list_store_append(u->phrases_store, &it);
            gtk_list_store_set(u->phrases_store, &it, 0, ln, -1);
        }
    }
    g_strfreev(lines);
    g_free(txt);
}

static gchar *prompt_text(GtkWindow *parent, const char *title, const char *initial)
{
    GtkWidget *dlg = gtk_dialog_new_with_buttons(title, parent,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "_Отмена", GTK_RESPONSE_CANCEL, "_ОК", GTK_RESPONSE_OK, NULL);
    GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget *entry = gtk_entry_new();
    if (initial) gtk_entry_set_text(GTK_ENTRY(entry), initial);
    gtk_box_pack_start(GTK_BOX(box), entry, TRUE, TRUE, 8);
    gtk_widget_show_all(dlg);
    gchar *res = NULL;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK)
        res = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));
    gtk_widget_destroy(dlg);
    return res;
}

static void on_phrase_add(GtkButton *b, gpointer d)
{
    (void)b;
    SettingsUI *u = d;
    gchar *t = prompt_text(GTK_WINDOW(u->dialog), "Новая реплика", "");
    if (t) {
        if (t[0]) {
            GtkTreeIter it;
            gtk_list_store_append(u->phrases_store, &it);
            gtk_list_store_set(u->phrases_store, &it, 0, t, -1);
            ui_sync_text_from_store(u);
        }
        g_free(t);
    }
}
static void on_phrase_edit(GtkButton *b, gpointer d)
{
    (void)b;
    SettingsUI *u = d;
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(u->phrases_view));
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) return;
    gchar *cur = NULL;
    gtk_tree_model_get(m, &it, 0, &cur, -1);
    gchar *t = prompt_text(GTK_WINDOW(u->dialog), "Изменить реплику", cur ? cur : "");
    if (t) {
        if (t[0]) {
            gtk_list_store_set(GTK_LIST_STORE(m), &it, 0, t, -1);
            ui_sync_text_from_store(u);
        }
        g_free(t);
    }
    g_free(cur);
}
static void on_phrase_del(GtkButton *b, gpointer d)
{
    (void)b;
    SettingsUI *u = d;
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(u->phrases_view));
    GtkTreeModel *m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) return;
    gtk_list_store_remove(GTK_LIST_STORE(m), &it);
    ui_sync_text_from_store(u);
}
static void on_phrase_refresh(GtkButton *b, gpointer d) { (void)b; ui_store_from_text(d); }

static GtkWidget *add_spin(GtkWidget *grid, int row, const char *label,
                           double min, double max, double step, double val, int digits)
{
    GtkWidget *l = gtk_label_new(label);
    gtk_widget_set_halign(l, GTK_ALIGN_START);
    GtkWidget *sp = gtk_spin_button_new_with_range(min, max, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(sp), digits);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(sp), val);
    gtk_widget_set_hexpand(sp, TRUE);
    gtk_grid_attach(GTK_GRID(grid), l, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), sp, 1, row, 1, 1);
    return sp;
}
static GtkWidget *add_check(GtkWidget *grid, int row, const char *label, gboolean val)
{
    GtkWidget *c = gtk_check_button_new_with_label(label);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c), val);
    gtk_widget_set_halign(c, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), c, 0, row, 2, 1);
    return c;
}

static void ui_set_from_config(SettingsUI *u)
{
    Pet *p = u->p;
    Config *c = &p->cfg;
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_gravity), c->gravity);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_air_drag), c->air_drag);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_friction), c->ground_friction);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_bf), c->bounce_floor);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_bw), c->bounce_wall);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_bc), c->bounce_ceil);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_maxvx), c->max_vx);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_maxvy), c->max_vy);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_jump), c->jump_force);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_throw), c->throw_mult);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_ease), c->drag_ease);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_walk), c->walk_speed);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_poke), c->poke_up);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_pokeh), c->poke_horiz);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_dbl), c->dbl_up);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_idlemin), c->idle_min);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_idlemax), c->idle_max);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_followdist), c->follow_dist);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_reveal), c->reveal_every);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_hold), c->bubble_hold);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_heartsmax), c->hearts_max);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(u->chk_hearts), c->hearts_enabled);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(u->chk_shadow), c->shadow_enabled);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_shadowop), c->shadow_opacity);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(u->chk_auto), c->auto_actions);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_kbaccel), c->kb_accel);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(u->chk_kb), p->kb_mode);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(u->chk_follow), p->follow);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(u->sp_scale), c->scale);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(u->chk_on_top), c->always_on_top);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(u->chk_speech), c->speech_enabled);

    gtk_list_store_clear(u->phrases_store);
    for (GList *it = p->phrases; it; it = it->next) {
        GtkTreeIter ti;
        gtk_list_store_append(u->phrases_store, &ti);
        gtk_list_store_set(u->phrases_store, &ti, 0, (const char *)it->data, -1);
    }
    ui_sync_text_from_store(u);
}

static void ui_defaults(SettingsUI *u)
{
    Pet *p = u->p;
    Config saved = p->cfg;
    GList *saved_ph = p->phrases;
    p->phrases = NULL;
    config_defaults(&p->cfg);
    phrases_default(p);
    ui_set_from_config(u);
    p->cfg = saved;
    p->phrases = saved_ph;
}

static void apply_settings(SettingsUI *u)
{
    Pet *p = u->p;
    Config *c = &p->cfg;
    double old_scale = c->scale;

    c->gravity = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_gravity));
    c->air_drag = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_air_drag));
    c->ground_friction = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_friction));
    c->bounce_floor = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_bf));
    c->bounce_wall = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_bw));
    c->bounce_ceil = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_bc));
    c->max_vx = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_maxvx));
    c->max_vy = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_maxvy));
    c->jump_force = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_jump));
    c->throw_mult = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_throw));
    c->drag_ease = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_ease));
    c->walk_speed = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_walk));
    c->poke_up = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_poke));
    c->poke_horiz = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_pokeh));
    c->dbl_up = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_dbl));
    c->idle_min = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(u->sp_idlemin));
    c->idle_max = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(u->sp_idlemax));
    if (c->idle_max < c->idle_min) c->idle_max = c->idle_min;
    c->follow_dist = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(u->sp_followdist));
    c->reveal_every = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(u->sp_reveal));
    c->bubble_hold = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(u->sp_hold));
    c->hearts_max = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(u->sp_heartsmax));
    c->hearts_enabled = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->chk_hearts));
    c->shadow_enabled = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->chk_shadow));
    c->shadow_opacity = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_shadowop));
    c->auto_actions = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->chk_auto));
    c->kb_accel = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_kbaccel));
    c->always_on_top = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->chk_on_top));
    c->scale = gtk_spin_button_get_value(GTK_SPIN_BUTTON(u->sp_scale));
    c->speech_enabled = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->chk_speech));

    p->follow = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->chk_follow));
    p->kb_mode = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->chk_kb));
    gtk_window_set_accept_focus(GTK_WINDOW(p->win), p->kb_mode);
    gtk_window_set_focus_on_map(GTK_WINDOW(p->win), p->kb_mode);

    ui_store_from_text(u);
    g_list_free_full(p->phrases, g_free);
    p->phrases = NULL;
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(u->phrases_store), &it);
    while (ok) {
        gchar *val = NULL;
        gtk_tree_model_get(GTK_TREE_MODEL(u->phrases_store), &it, 0, &val, -1);
        if (val) { p->phrases = g_list_append(p->phrases, val); }
        ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(u->phrases_store), &it);
    }
    if (!p->phrases) phrases_default(p);

    gtk_window_set_keep_above(GTK_WINDOW(p->win), c->always_on_top);
    gtk_window_set_keep_above(GTK_WINDOW(p->shadow), c->always_on_top);
    gtk_window_set_keep_above(GTK_WINDOW(p->bubble), c->always_on_top);

    if (fabs(c->scale - old_scale) > 0.001) rebuild_variants(p);

    config_save(p);
}

static void on_settings_destroy(GtkWidget *w, gpointer d)
{
    SettingsUI *u = d;
    Pet *p = u->p;
    if (p->settings_dialog == w) p->settings_dialog = NULL;
    if (p->sui == u) p->sui = NULL;
    g_free(u);
}

static void on_settings_response(GtkDialog *dlg, gint resp, gpointer d)
{
    SettingsUI *u = d;
    if (resp == GTK_RESPONSE_APPLY) {
        apply_settings(u);
    } else if (resp == GTK_RESPONSE_REJECT) {
        ui_defaults(u);
    } else {
        gtk_widget_destroy(GTK_WIDGET(dlg));
    }
}

static void open_settings(Pet *p)
{
    if (p->settings_dialog) {
        gtk_window_present(GTK_WINDOW(p->settings_dialog));
        return;
    }
    SettingsUI *u = g_new0(SettingsUI, 1);
    u->p = p;
    p->sui = u;

    GtkWidget *dlg = gtk_dialog_new_with_buttons("Настройки Сайори", NULL,
        GTK_DIALOG_DESTROY_WITH_PARENT,
        "_Сброс", GTK_RESPONSE_REJECT,
        "_Применить", GTK_RESPONSE_APPLY,
        "_Закрыть", GTK_RESPONSE_CLOSE, NULL);
    u->dialog = dlg;
    p->settings_dialog = dlg;
    gtk_window_set_default_size(GTK_WINDOW(dlg), 560, 620);
    gtk_window_set_position(GTK_WINDOW(dlg), GTK_WIN_POS_CENTER);
    g_signal_connect(dlg, "response", G_CALLBACK(on_settings_response), u);
    g_signal_connect(dlg, "destroy", G_CALLBACK(on_settings_destroy), u);

    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget *note = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(content), note, TRUE, TRUE, 6);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_widget_set_margin_start(grid, 10); gtk_widget_set_margin_top(grid, 10);
    gtk_widget_set_margin_end(grid, 10); gtk_widget_set_margin_bottom(grid, 10);
    int r = 0;
    u->sp_gravity = add_spin(grid, r++, "Гравитация", 0, 3, 0.05, p->cfg.gravity, 2);
    u->sp_air_drag = add_spin(grid, r++, "Сопротивление воздуха", 0.9, 1.0, 0.001, p->cfg.air_drag, 3);
    u->sp_friction = add_spin(grid, r++, "Трение о землю", 0, 1, 0.01, p->cfg.ground_friction, 2);
    u->sp_bf = add_spin(grid, r++, "Отскок от пола", 0, 1, 0.01, p->cfg.bounce_floor, 2);
    u->sp_bw = add_spin(grid, r++, "Отскок от стен", 0, 1, 0.01, p->cfg.bounce_wall, 2);
    u->sp_bc = add_spin(grid, r++, "Отскок от потолка", 0, 1, 0.01, p->cfg.bounce_ceil, 2);
    u->sp_maxvx = add_spin(grid, r++, "Макс. скорость по X", 2, 80, 0.5, p->cfg.max_vx, 1);
    u->sp_maxvy = add_spin(grid, r++, "Макс. скорость по Y", 2, 80, 0.5, p->cfg.max_vy, 1);
    u->sp_jump = add_spin(grid, r++, "Сила прыжка", 1, 40, 0.5, p->cfg.jump_force, 1);
    u->sp_throw = add_spin(grid, r++, "Множитель силы инерции (бросок)", 0, 3, 0.05, p->cfg.throw_mult, 2);
    u->sp_ease = add_spin(grid, r++, "Сглаживание перетаскивания", 0.05, 0.98, 0.01, p->cfg.drag_ease, 2);
    u->sp_walk = add_spin(grid, r++, "Скорость ходьбы", 0.2, 12, 0.1, p->cfg.walk_speed, 1);
    u->sp_poke = add_spin(grid, r++, "Сила тычка (вверх)", 0, 30, 0.5, p->cfg.poke_up, 1);
    u->sp_pokeh = add_spin(grid, r++, "Сила тычка (в стороны)", 0, 20, 0.5, p->cfg.poke_horiz, 1);
    u->sp_dbl = add_spin(grid, r++, "Сила двойного клика", 0, 40, 0.5, p->cfg.dbl_up, 1);
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), grid);
    gtk_notebook_append_page(GTK_NOTEBOOK(note), scroll, gtk_label_new("Физика"));

    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_widget_set_margin_start(grid, 10); gtk_widget_set_margin_top(grid, 10);
    gtk_widget_set_margin_end(grid, 10); gtk_widget_set_margin_bottom(grid, 10);
    r = 0;
    u->sp_idlemin = add_spin(grid, r++, "Пауза до действия, мин (кадры)", 10, 600, 5, p->cfg.idle_min, 0);
    u->sp_idlemax = add_spin(grid, r++, "Пауза до действия, макс (кадры)", 10, 600, 5, p->cfg.idle_max, 0);
    u->sp_followdist = add_spin(grid, r++, "Дистанция следования (px)", 5, 400, 5, p->cfg.follow_dist, 0);
    u->sp_reveal = add_spin(grid, r++, "Скорость текста (кадров/буква)", 1, 8, 1, p->cfg.reveal_every, 0);
    u->sp_hold = add_spin(grid, r++, "Держать облачко (кадры)", 30, 900, 10, p->cfg.bubble_hold, 0);
    u->sp_heartsmax = add_spin(grid, r++, "Макс. сердечек", 2, 40, 1, p->cfg.hearts_max, 0);
    u->chk_hearts = add_check(grid, r++, "Сердечки включены", p->cfg.hearts_enabled);
    u->chk_shadow = add_check(grid, r++, "Тень включена", p->cfg.shadow_enabled);
    u->sp_shadowop = add_spin(grid, r++, "Непрозрачность тени", 0, 1, 0.05, p->cfg.shadow_opacity, 2);
    u->chk_auto = add_check(grid, r++, "Случайные действия (ходить/прыгать/говорить)", p->cfg.auto_actions);
    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), grid);
    gtk_notebook_append_page(GTK_NOTEBOOK(note), scroll, gtk_label_new("Поведение"));

    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_widget_set_margin_start(grid, 10); gtk_widget_set_margin_top(grid, 10);
    gtk_widget_set_margin_end(grid, 10); gtk_widget_set_margin_bottom(grid, 10);
    r = 0;
    u->sp_kbaccel = add_spin(grid, r++, "Ускорение с клавиатуры", 0.1, 4, 0.05, p->cfg.kb_accel, 2);
    u->chk_kb = add_check(grid, r++, "Управление с клавиатуры включено", p->kb_mode);
    u->chk_follow = add_check(grid, r++, "Следовать за мышью", p->follow);
    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), grid);
    gtk_notebook_append_page(GTK_NOTEBOOK(note), scroll, gtk_label_new("Управление"));

    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_widget_set_margin_start(grid, 10); gtk_widget_set_margin_top(grid, 10);
    gtk_widget_set_margin_end(grid, 10); gtk_widget_set_margin_bottom(grid, 10);
    r = 0;
    u->sp_scale = add_spin(grid, r++, "Масштаб Сайори", 0.4, 2.0, 0.05, p->cfg.scale, 2);
    u->chk_on_top = add_check(grid, r++, "Всегда поверх окон", p->cfg.always_on_top);
    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), grid);
    gtk_notebook_append_page(GTK_NOTEBOOK(note), scroll, gtk_label_new("Внешний вид"));

    GtkWidget *vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(vb, 10); gtk_widget_set_margin_top(vb, 10);
    gtk_widget_set_margin_end(vb, 10); gtk_widget_set_margin_bottom(vb, 10);
    u->chk_speech = gtk_check_button_new_with_label("Реплики включены");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(u->chk_speech), p->cfg.speech_enabled);
    gtk_box_pack_start(GTK_BOX(vb), u->chk_speech, FALSE, FALSE, 0);

    GtkWidget *hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    u->phrases_store = gtk_list_store_new(1, G_TYPE_STRING);
    u->phrases_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(u->phrases_store));
    GtkCellRenderer *cr = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes("Реплика", cr, "text", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(u->phrases_view), col);
    GtkWidget *vscroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(vscroll, -1, 150);
    gtk_container_add(GTK_CONTAINER(vscroll), u->phrases_view);
    gtk_box_pack_start(GTK_BOX(hb), vscroll, TRUE, TRUE, 0);
    GtkWidget *bb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *bt_add = gtk_button_new_with_label("Добавить");
    GtkWidget *bt_edit = gtk_button_new_with_label("Изменить");
    GtkWidget *bt_del = gtk_button_new_with_label("Удалить");
    g_signal_connect(bt_add, "clicked", G_CALLBACK(on_phrase_add), u);
    g_signal_connect(bt_edit, "clicked", G_CALLBACK(on_phrase_edit), u);
    g_signal_connect(bt_del, "clicked", G_CALLBACK(on_phrase_del), u);
    gtk_box_pack_start(GTK_BOX(bb), bt_add, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bb), bt_edit, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bb), bt_del, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), bb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, TRUE, TRUE, 0);

    GtkWidget *lbl = gtk_label_new("Многострочный режим: одна реплика на строку");
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(vb), lbl, FALSE, FALSE, 0);
    u->phrases_text = gtk_text_view_new();
    GtkWidget *tscroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(tscroll, -1, 120);
    gtk_container_add(GTK_CONTAINER(tscroll), u->phrases_text);
    gtk_box_pack_start(GTK_BOX(vb), tscroll, TRUE, TRUE, 0);
    GtkWidget *bt_refresh = gtk_button_new_with_label("Применить из текста");
    g_signal_connect(bt_refresh, "clicked", G_CALLBACK(on_phrase_refresh), u);
    gtk_widget_set_halign(bt_refresh, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(vb), bt_refresh, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(note), vb, gtk_label_new("Реплики"));

    ui_set_from_config(u);

    gtk_widget_show_all(dlg);
}

int main(int argc, char **argv)
{
    gtk_init(&argc, &argv);
    memset(&P, 0, sizeof(P));
    Pet *p = &P;
    p->rng = g_rand_new();
    p->composited = gdk_screen_is_composited(gdk_screen_get_default());
    config_load(p);

    GdkDisplay *disp = gdk_display_get_default();
    GdkMonitor *mon = gdk_display_get_primary_monitor(disp);
    if (!mon) mon = gdk_display_get_monitor(disp, 0);
    GdkRectangle geo = {0, 0, gdk_screen_width(), gdk_screen_height()};
    if (mon) gdk_monitor_get_workarea(mon, &geo);
    p->wa_x = geo.x; p->wa_y = geo.y; p->wa_w = geo.width; p->wa_h = geo.height;

    p->base_r = pixbuf_from_rgba(SPRITE_RGBA, SPRITE_W, SPRITE_H);
    p->base_l = gdk_pixbuf_flip(p->base_r, TRUE);
    build_variants(p);
    compute_layout(p);

    p->ground_win_y = p->wa_y + p->wa_h - 6 - p->feet_offset;
    p->win_x = p->wa_x + (p->wa_w - p->W) / 2.0;
    p->win_y = p->ground_win_y;
    p->facing = p->applied_facing = 0;
    p->vi = p->applied_vi = 0;
    p->last_wx = p->last_wy = 1000000;
    p->shadow_size_w = p->shadow_size_h = -1;
    p->shadow_op = -1;

    p->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(p->win), "Сайори");
    gtk_window_set_decorated(GTK_WINDOW(p->win), FALSE);
    gtk_window_set_keep_above(GTK_WINDOW(p->win), p->cfg.always_on_top);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(p->win), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(p->win), TRUE);
    gtk_window_set_accept_focus(GTK_WINDOW(p->win), p->kb_mode);
    gtk_window_set_focus_on_map(GTK_WINDOW(p->win), p->kb_mode);
    gtk_window_set_type_hint(GTK_WINDOW(p->win), GDK_WINDOW_TYPE_HINT_UTILITY);
    apply_transparent_css(p->win);
    gtk_window_set_default_size(GTK_WINDOW(p->win), p->W, p->H);
    gtk_window_resize(GTK_WINDOW(p->win), p->W, p->H);
    GdkVisual *vis = gdk_screen_get_rgba_visual(gtk_widget_get_screen(p->win));
    if (vis) gtk_widget_set_visual(p->win, vis);

    g_signal_connect(p->win, "draw", G_CALLBACK(pet_draw), p);
    g_signal_connect(p->win, "realize", G_CALLBACK(pet_realize), p);
    g_signal_connect(p->win, "button-press-event", G_CALLBACK(on_press_ev), p);
    g_signal_connect(p->win, "motion-notify-event", G_CALLBACK(on_motion), p);
    g_signal_connect(p->win, "button-release-event", G_CALLBACK(on_release), p);
    g_signal_connect(p->win, "key-press-event", G_CALLBACK(on_key_press), p);
    g_signal_connect(p->win, "key-release-event", G_CALLBACK(on_key_release), p);
    g_signal_connect(p->win, "delete-event", G_CALLBACK(on_delete), p);
    gtk_widget_add_events(p->win, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                                  GDK_POINTER_MOTION_MASK | GDK_KEY_PRESS_MASK | GDK_KEY_RELEASE_MASK);

    p->shadow = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    style_overlay(p->shadow);
    gtk_window_set_keep_above(GTK_WINDOW(p->shadow), p->cfg.always_on_top);
    gtk_window_set_default_size(GTK_WINDOW(p->shadow), (int)(SPRITE_W * 0.7), 16);
    gtk_window_resize(GTK_WINDOW(p->shadow), (int)(SPRITE_W * 0.7), 16);
    GdkVisual *v2 = gdk_screen_get_rgba_visual(gtk_widget_get_screen(p->shadow));
    if (v2) gtk_widget_set_visual(p->shadow, v2);
    g_signal_connect(p->shadow, "draw", G_CALLBACK(shadow_draw), NULL);
    g_signal_connect(p->shadow, "realize", G_CALLBACK(on_overlay_realize), NULL);

    p->bubble = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    style_overlay(p->bubble);
    gtk_window_set_keep_above(GTK_WINDOW(p->bubble), p->cfg.always_on_top);
    GdkVisual *v3 = gdk_screen_get_rgba_visual(gtk_widget_get_screen(p->bubble));
    if (v3) gtk_widget_set_visual(p->bubble, v3);
    g_signal_connect(p->bubble, "draw", G_CALLBACK(bubble_draw), p);
    g_signal_connect(p->bubble, "realize", G_CALLBACK(on_overlay_realize), NULL);

    p->pet_menu = build_menu(p);

    GdkPixbuf *iconpb = gdk_pixbuf_scale_simple(p->var[0][0].pb, 22, 22, GDK_INTERP_BILINEAR);
    if (!iconpb) {
        int w = gdk_pixbuf_get_width(p->var[0][0].pb), h = gdk_pixbuf_get_height(p->var[0][0].pb);
        double s = 22.0 / (w > h ? w : h);
        iconpb = gdk_pixbuf_scale_simple(p->var[0][0].pb, MAX(1, (int)(w * s)), MAX(1, (int)(h * s)), GDK_INTERP_BILINEAR);
    }
    p->tray = gtk_status_icon_new_from_pixbuf(iconpb);
    gtk_status_icon_set_tooltip_text(p->tray, "Сайори — клик, чтобы показать/скрыть");
    gtk_status_icon_set_visible(p->tray, TRUE);
    g_signal_connect(p->tray, "popup-menu", G_CALLBACK(tray_popup), p);
    g_signal_connect(p->tray, "activate", G_CALLBACK(tray_toggle), p);
    g_object_unref(iconpb);

    gtk_widget_show_all(p->win);
    gtk_widget_hide(p->shadow);
    gtk_widget_hide(p->bubble);
    gtk_window_move(GTK_WINDOW(p->win), (int)p->win_x, (int)p->win_y);
    GdkWindow *pw = gtk_widget_get_window(p->win);
    if (pw) gdk_window_raise(pw);

    p->st = ST_IDLE;
    p->state_timer = (int)g_rand_int_range(p->rng, p->cfg.idle_min, p->cfg.idle_max + 1);
    p->bob = 0;

    g_timeout_add(FRAME_MS, frame_cb, p);
    gtk_main();
    return 0;
}