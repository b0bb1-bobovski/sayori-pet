#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/extensions/shape.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

#include "sayori_sprite.h"

#define NVAR 4
#define FRAME_MS 16
#define MAX_HEARTS 16
#define DRAG_EASE 0.55
#define WALK_SPEED 2.6
#define GRAVITY 0.55
#define AIR_DRAG 0.999
#define GROUND_FRICTION 0.80
#define BOUNCE_FLOOR 0.50
#define BOUNCE_WALL 0.62
#define BOUNCE_CEIL 0.45
#define JUMP_VEL (-10.5)
#define MAX_VX 24.0
#define MAX_VY 28.0
#define KB_ACCEL 0.75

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

static const char *LINES[] = {
    "Хе-хе~ Привет!",
    "Не забудь отдохнуть, ладно?",
    "Ты сегодня просто молодец!",
    "Может, сделаем перерыв?",
    "Как делишки?",
    "Я тут просто гуляю~",
    "Обнимашки?",
    "Не грусти, всё получится!",
    "Я рядышком, если что.",
    "Поэзия — это здорово!",
    "Пойдём погуляем вместе?",
    "Хочешь конфетку?",
    "Улыбнись, и день станет лучше!",
    "Я тебя не отвлекаю?",
    "Ты лучший!",
    "Ммм, вкусняшки...",
};
#define N_LINES ((int)(sizeof(LINES) / sizeof(LINES[0])))

typedef struct {
    GtkWidget *win, *shadow, *bubble, *pet_menu;
    GtkStatusIcon *tray;
    GRand *rng;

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
} Pet;

static Pet P;

static int clampi(int v, int lo, int hi) { if (v < lo) return lo; if (v > hi) return hi; return v; }
static double clampd(double v, double lo, double hi) { if (v < lo) return lo; if (v > hi) return hi; return v; }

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
    if (!p->composited) return;
    for (int i = 0; i < n && p->heart_count < MAX_HEARTS; i++) {
        Heart *h = g_new0(Heart, 1);
        int size = (int)g_rand_int_range(p->rng, 16, 26);
        h->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        style_overlay(h->win);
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

static void say_random(Pet *p) { show_bubble(p, LINES[g_rand_int_range(p->rng, 0, N_LINES)]); }

static void poke(Pet *p)
{
    p->vx = g_rand_double_range(p->rng, -6, 6);
    p->vy = g_rand_double_range(p->rng, -9, -6);
    p->st = ST_AIR;
    say_random(p);
    spawn_hearts(p, 2);
}

static void pick_action(Pet *p)
{
    int r = (int)g_rand_int_range(p->rng, 0, 100);
    if (p->follow) {
        if (r < 55) say_random(p);
        else if (r < 80) { p->vy = JUMP_VEL; p->st = ST_AIR; }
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
        p->vy = JUMP_VEL;
        p->st = ST_AIR;
    } else if (r < 80) {
        p->facing ^= 1;
        p->state_timer = g_rand_int_range(p->rng, 30, 80);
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
        p->vx = g_rand_double_range(p->rng, -5, 5);
        p->vy = -13.0;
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
        p->vx = clampd(p->drag_vx, -MAX_VX, MAX_VX);
        p->vy = clampd(p->drag_vy, -MAX_VY, MAX_VY);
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
        if (grounded(p)) { p->vy = JUMP_VEL; p->st = ST_AIR; }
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
    p->vx *= GROUND_FRICTION;
    if (fabs(p->vx) < 0.06) p->vx = 0;
    double left = p->wa_x, right = p->wa_x + p->wa_w - p->W;
    if (p->win_x < left) { p->win_x = left; if (p->vx < 0) p->vx = -p->vx * 0.3; }
    if (p->win_x > right) { p->win_x = right; if (p->vx > 0) p->vx = -p->vx * 0.3; }
    p->win_y = p->ground_win_y;
}

static void air_step(Pet *p)
{
    p->vy += GRAVITY;
    p->vx *= AIR_DRAG;
    p->win_x += p->vx;
    p->win_y += p->vy;

    double left = p->wa_x, right = p->wa_x + p->wa_w - p->W;
    if (p->win_x < left) {
        p->win_x = left;
        if (p->vx < 0) { p->vx = -p->vx * BOUNCE_WALL; if (fabs(p->vx) > 3) spawn_hearts(p, 1); }
    }
    if (p->win_x > right) {
        p->win_x = right;
        if (p->vx > 0) { p->vx = -p->vx * BOUNCE_WALL; if (fabs(p->vx) > 3) spawn_hearts(p, 1); }
    }
    if (p->win_y < p->wa_y) {
        p->win_y = p->wa_y;
        if (p->vy < 0) p->vy = -p->vy * BOUNCE_CEIL;
    }
    if (p->win_y >= p->ground_win_y) {
        p->win_y = p->ground_win_y;
        if (p->vy > 2.2) {
            double imp = p->vy;
            p->vy = -p->vy * BOUNCE_FLOOR;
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
        if (p->key_left && !p->key_right) p->vx -= KB_ACCEL;
        else if (p->key_right && !p->key_left) p->vx += KB_ACCEL;
        p->vx = clampd(p->vx, -MAX_VX, MAX_VX);
        if ((p->key_left || p->key_right) && p->st == ST_WALK) p->st = ST_IDLE;
    }

    if (p->st == ST_DRAG) {
        p->win_x += (p->tgt_x - p->win_x) * DRAG_EASE;
        p->win_y += (p->tgt_y - p->win_y) * DRAG_EASE;
        p->bob = 0;
        if (fabs(p->drag_vx) > 2.0) p->facing = p->drag_vx < 0 ? 1 : 0;
    } else if (p->st == ST_AIR) {
        air_step(p);
        if (fabs(p->vx) > 1.2) p->facing = p->vx < 0 ? 1 : 0;
    } else if (p->st == ST_LAND) {
        ground_step(p);
        if (--p->land_timer <= 0) { p->st = ST_IDLE; p->state_timer = 40; }
    } else if (p->st == ST_WALK) {
        double dx = p->walk_target - p->win_x;
        int want = dx > 0 ? 0 : 1;
        if (want != p->facing) p->facing = want;
        if (fabs(dx) <= WALK_SPEED) {
            p->win_x = clampd(p->walk_target, p->wa_x, p->wa_x + p->wa_w - p->W);
            p->vx = 0;
            p->st = ST_IDLE;
            p->state_timer = g_rand_int_range(p->rng, 50, 150);
        } else {
            p->win_x += (dx > 0 ? WALK_SPEED : -WALK_SPEED);
        }
        p->win_y = p->ground_win_y;
    } else {
        if (p->follow) {
            int cx, cy;
            get_cursor(&cx, &cy);
            (void)cy;
            double target = clampd((double)cx - p->W / 2.0, p->wa_x, p->wa_x + p->wa_w - p->W);
            double center = p->win_x + p->W / 2.0;
            if (fabs(center - cx) > 55) {
                p->walk_target = target;
                if (p->st == ST_IDLE) p->st = ST_WALK;
            } else if (p->st == ST_WALK) {
                p->st = ST_IDLE;
                p->vx = 0;
                p->state_timer = 40;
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

    if (p->composited) {
        double height = p->ground_win_y - p->win_y;
        if (height < 0) height = 0;
        double scale = clampd(1.0 - height / 650.0, 0.32, 1.0);
        int bw = (int)(SPRITE_W * 0.7), bh = 16;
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
        double op = clampd(scale, 0.25, 1.0);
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
            if (p->tick % 2 == 0) p->reveal++;
            if (p->reveal > p->full_chars) p->reveal = p->full_chars;
            gtk_widget_queue_draw(p->bubble);
        } else {
            p->bubble_timer++;
            if (p->bubble_timer > 150) hide_bubble(p);
        }
        position_bubble(p);
    }

    update_hearts(p);
    return G_SOURCE_CONTINUE;
}

static void menu_talk(GtkMenuItem *mi, gpointer d) { (void)mi; say_random(d); }
static void menu_jump(GtkMenuItem *mi, gpointer d)
{
    (void)mi; Pet *p = d;
    if (grounded(p)) { p->vy = JUMP_VEL; p->st = ST_AIR; }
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
static void menu_follow(GtkCheckMenuItem *mi, gpointer d)
{
    Pet *p = d;
    p->follow = gtk_check_menu_item_get_active(mi);
}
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
    i = gtk_menu_item_new_with_label("Выход");
    g_signal_connect(i, "activate", G_CALLBACK(tray_quit), p);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    gtk_widget_show_all(m);
    gtk_menu_popup(GTK_MENU(m), NULL, NULL, gtk_status_icon_position_menu, icon, button, time);
}

static GdkPixbuf *scaled_icon(GdkPixbuf *src, int size)
{
    int w = gdk_pixbuf_get_width(src), h = gdk_pixbuf_get_height(src);
    double s = (double)size / (w > h ? w : h);
    return gdk_pixbuf_scale_simple(src, MAX(1, (int)(w * s)), MAX(1, (int)(h * s)), GDK_INTERP_BILINEAR);
}

static gboolean on_delete(GtkWidget *w, GdkEvent *ev, gpointer d)
{
    (void)w; (void)ev; (void)d;
    gtk_main_quit();
    return TRUE;
}

static void build_variants(Pet *p)
{
    GdkPixbuf *right = pixbuf_from_rgba(SPRITE_RGBA, SPRITE_W, SPRITE_H);
    GdkPixbuf *left = gdk_pixbuf_flip(right, TRUE);
    for (int f = 0; f < 2; f++) {
        GdkPixbuf *src = f ? left : right;
        for (int v = 0; v < NVAR; v++) {
            int pw = MAX(1, (int)lround(SPRITE_W * VAR_SX[v]));
            int ph = MAX(1, (int)lround(SPRITE_H * VAR_SY[v]));
            p->var[f][v].pb = gdk_pixbuf_scale_simple(src, pw, ph, GDK_INTERP_BILINEAR);
        }
    }
    g_object_unref(right);
    g_object_unref(left);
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

int main(int argc, char **argv)
{
    gtk_init(&argc, &argv);
    memset(&P, 0, sizeof(P));
    Pet *p = &P;
    p->rng = g_rand_new();
    p->composited = gdk_screen_is_composited(gdk_screen_get_default());

    GdkDisplay *disp = gdk_display_get_default();
    GdkMonitor *mon = gdk_display_get_primary_monitor(disp);
    if (!mon) mon = gdk_display_get_monitor(disp, 0);
    GdkRectangle geo = {0, 0, gdk_screen_width(), gdk_screen_height()};
    if (mon) gdk_monitor_get_workarea(mon, &geo);
    p->wa_x = geo.x; p->wa_y = geo.y; p->wa_w = geo.width; p->wa_h = geo.height;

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
    gtk_window_set_keep_above(GTK_WINDOW(p->win), TRUE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(p->win), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(p->win), TRUE);
    gtk_window_set_accept_focus(GTK_WINDOW(p->win), FALSE);
    gtk_window_set_focus_on_map(GTK_WINDOW(p->win), FALSE);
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
    gtk_window_set_default_size(GTK_WINDOW(p->shadow), (int)(SPRITE_W * 0.7), 16);
    gtk_window_resize(GTK_WINDOW(p->shadow), (int)(SPRITE_W * 0.7), 16);
    GdkVisual *v2 = gdk_screen_get_rgba_visual(gtk_widget_get_screen(p->shadow));
    if (v2) gtk_widget_set_visual(p->shadow, v2);
    g_signal_connect(p->shadow, "draw", G_CALLBACK(shadow_draw), NULL);
    g_signal_connect(p->shadow, "realize", G_CALLBACK(on_overlay_realize), NULL);

    p->bubble = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    style_overlay(p->bubble);
    GdkVisual *v3 = gdk_screen_get_rgba_visual(gtk_widget_get_screen(p->bubble));
    if (v3) gtk_widget_set_visual(p->bubble, v3);
    g_signal_connect(p->bubble, "draw", G_CALLBACK(bubble_draw), p);
    g_signal_connect(p->bubble, "realize", G_CALLBACK(on_overlay_realize), NULL);

    p->pet_menu = build_menu(p);

    GdkPixbuf *iconpb = scaled_icon(p->var[0][0].pb, 22);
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
    p->state_timer = 80;
    p->bob = 0;

    g_timeout_add(FRAME_MS, frame_cb, p);
    gtk_main();
    return 0;
}