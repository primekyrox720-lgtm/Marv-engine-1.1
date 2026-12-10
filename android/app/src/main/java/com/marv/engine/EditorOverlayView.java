package com.marv.engine;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.MotionEvent;
import android.view.View;

/**
 * Lightweight Android editor chrome drawn above the NativeActivity Vulkan surface.
 * The viewport remains the real engine surface; panels are an initial native UI shell.
 */
final class EditorOverlayView extends View {
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float d;
    private String selected = "Maison_01";
    private String tab = "Tous";
    private boolean playing = false;
    private boolean trackingUiTouch = false;
    private final String[] objects = {"Environnement", "DirectionalLight", "Sky", "Ville", "Rue_Principale",
            "Maison_01", "Maison_02", "Voiture_01", "Voiture_02", "Lampadaire", "Arbre_01", "Joueur"};

    EditorOverlayView(Context context) {
        super(context);
        d = getResources().getDisplayMetrics().density;
        setLayerType(View.LAYER_TYPE_HARDWARE, null);
        setFocusable(false);
    }

    private float px(float v) { return v * d; }
    private void fill(Canvas c, float l, float t, float r, float b, int color, float radius) {
        p.setColor(color); p.setStyle(Paint.Style.FILL);
        c.drawRoundRect(new RectF(px(l), px(t), px(r), px(b)), px(radius), px(radius), p);
    }
    private void stroke(Canvas c, float l, float t, float r, float b, int color) {
        p.setColor(color); p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(px(1));
        c.drawRoundRect(new RectF(px(l), px(t), px(r), px(b)), px(5), px(5), p);
        p.setStyle(Paint.Style.FILL);
    }
    private void text(Canvas c, String s, float x, float y, float size, int color, boolean bold) {
        p.setStyle(Paint.Style.FILL); p.setColor(color); p.setTextSize(px(size));
        p.setTypeface(bold ? TypefaceHolder.BOLD : TypefaceHolder.NORMAL);
        c.drawText(s, px(x), px(y), p);
    }
    private static final class TypefaceHolder {
        static final android.graphics.Typeface NORMAL = android.graphics.Typeface.create("sans-serif", 0);
        static final android.graphics.Typeface BOLD = android.graphics.Typeface.create("sans-serif-medium", 0);
    }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float w = getWidth() / d, h = getHeight() / d;
        float top = 42, bottom = Math.max(top + 100, h - 116);
        float left = 184, right = 190;
        float rightX = Math.max(left + 170, w - right);
        int panel = Color.rgb(27, 30, 37), panel2 = Color.rgb(34, 38, 47);
        int line = Color.rgb(57, 63, 75), white = Color.rgb(232, 236, 244);
        int muted = Color.rgb(151, 160, 176), blue = Color.rgb(35, 139, 255);
        int dark = Color.rgb(17, 19, 24);

        // Top bar
        fill(canvas, 0, 0, w, 42, dark, 0);
        text(canvas, "M", 12, 29, 25, blue, true);
        text(canvas, "Marv Engine", 43, 27, 17, white, true);
        text(canvas, "v1.1", 132, 26, 10, muted, false);
        fill(canvas, w * .46f, 7, w * .46f + 34, 35, panel2, 6);
        text(canvas, playing ? "Ⅱ" : "▶", w * .46f + 11, 26, 16, blue, true);
        fill(canvas, w - 112, 8, w - 9, 34, panel2, 6);
        fill(canvas, w - 99, 18, w - 92, 25, Color.rgb(45, 205, 110), 4);
        text(canvas, "Android", w - 85, 26, 11, white, true);

        // Left scene hierarchy
        fill(canvas, 5, 48, left, bottom, panel, 5);
        text(canvas, "HIÉRARCHIE", 14, 67, 11, white, true);
        fill(canvas, 10, 75, left - 6, 99, panel2, 4);
        text(canvas, "+ Ajouter", 17, 92, 11, white, false);
        float y = 121;
        for (int i = 0; i < objects.length; i++) {
            String name = objects[i];
            boolean active = name.equals(selected);
            if (active) fill(canvas, 10, y - 15, left - 7, y + 5, Color.rgb(37, 76, 120), 3);
            int indent = (i == 1 || i == 2 || i >= 5) ? 18 : 0;
            text(canvas, (i == 0 || i == 3 || i == 4 || i == 11) ? "▾" : "◇", 13 + indent, y, 10, blue, true);
            text(canvas, name, 29 + indent, y, 10, active ? white : muted, active);
            y += 23;
            if (y > bottom - 10) break;
        }

        // Right inspector
        fill(canvas, rightX, 48, w - 5, bottom, panel, 5);
        text(canvas, "INSPECTEUR", rightX + 10, 67, 11, white, true);
        fill(canvas, rightX + 8, 77, w - 13, 105, panel2, 4);
        text(canvas, "◇  " + selected, rightX + 17, 94, 11, white, true);
        text(canvas, "TRANSFORM", rightX + 12, 128, 10, white, true);
        text(canvas, "Position", rightX + 14, 151, 10, muted, false);
        text(canvas, "X 0.0    Y 0.0    Z 0.0", rightX + 14, 168, 9, white, false);
        text(canvas, "Rotation", rightX + 14, 193, 10, muted, false);
        text(canvas, "X 0.0    Y 0.0    Z 0.0", rightX + 14, 210, 9, white, false);
        text(canvas, "Échelle", rightX + 14, 235, 10, muted, false);
        text(canvas, "X 1.0    Y 1.0    Z 1.0", rightX + 14, 252, 9, white, false);
        stroke(canvas, rightX + 8, 270, w - 13, 271, line);
        text(canvas, "RENDU", rightX + 12, 292, 10, white, true);
        text(canvas, "Visible", rightX + 14, 316, 10, muted, false);
        fill(canvas, w - 43, 304, w - 22, 317, blue, 7);
        text(canvas, "Ombres", rightX + 14, 340, 10, muted, false);
        fill(canvas, w - 43, 328, w - 22, 341, blue, 7);
        text(canvas, "Mesh", rightX + 14, 366, 10, muted, false);
        fill(canvas, rightX + 12, 374, w - 14, 397, panel2, 4);
        text(canvas, "Aucun asset lié", rightX + 20, 389, 9, muted, false);

        // Bottom asset store and console
        float by = h - 111;
        fill(canvas, 5, by, Math.max(left + 120, w * .34f), h - 5, panel, 5);
        text(canvas, "ASSET STORE", 14, by + 19, 11, white, true);
        String[] tabs = {"Tous", "Modèles", "Textures", "Sons"};
        float tx = 14;
        for (String t : tabs) {
            if (t.equals(tab)) fill(canvas, tx - 4, by + 25, tx + 43, by + 46, Color.rgb(37, 76, 120), 4);
            text(canvas, t, tx, by + 40, 9, t.equals(tab) ? white : muted, false);
            tx += t.equals("Textures") ? 55 : 47;
        }
        String[] assets = {"Maison", "Voiture", "Arbre", "Route"};
        tx = 14;
        for (String a : assets) {
            fill(canvas, tx, by + 53, tx + 42, by + 91, panel2, 4);
            text(canvas, "◇", tx + 15, by + 77, 17, blue, true);
            text(canvas, a, tx, by + 104, 8, muted, false);
            tx += 49;
        }

        float consoleL = Math.max(left + 120, w * .34f) + 7;
        float consoleR = Math.max(consoleL + 100, w - right - 198);
        fill(canvas, consoleL, by, consoleR, h - 5, panel, 5);
        text(canvas, "CONSOLE", consoleL + 10, by + 19, 11, white, true);
        text(canvas, "[INFO] Interface éditeur initialisée", consoleL + 10, by + 44, 9, blue, false);
        text(canvas, "[INFO] Surface Vulkan en arrière-plan", consoleL + 10, by + 62, 9, blue, false);
        text(canvas, "[INFO] Hiérarchie de démonstration", consoleL + 10, by + 80, 9, muted, false);

        // Preview / run panel
        float previewL = consoleR + 7;
        if (previewL < w - 150) {
            fill(canvas, previewL, by, w - 5, h - 5, panel, 5);
            text(canvas, "APERÇU", previewL + 10, by + 19, 10, white, true);
            fill(canvas, previewL + 8, by + 27, w - 13, h - 35, Color.rgb(37, 49, 61), 3);
            text(canvas, "Viewport Vulkan", previewL + 17, by + 53, 9, white, false);
            fill(canvas, w - 92, h - 30, w - 14, h - 10, blue, 5);
            text(canvas, playing ? "ARRÊTER" : "LANCER", w - 83, h - 16, 9, white, true);
        }

        // Bottom status
        fill(canvas, 0, h - 4, w, h, Color.rgb(33, 170, 91), 0);
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        float x = e.getX() / d, y = e.getY() / d;
        float w = getWidth() / d, h = getHeight() / d;
        float left = 184, rightX = Math.max(left + 170, w - 190), by = h - 111;
        if (e.getAction() == MotionEvent.ACTION_DOWN) {
            trackingUiTouch = y < 42 || x < left || x > rightX || y > by;
            return trackingUiTouch; // let touches in the central viewport reach the NativeActivity surface
        }
        if (!trackingUiTouch) return false;
        if (e.getAction() != MotionEvent.ACTION_UP) return true;
        trackingUiTouch = false;
        if (y < 42 && x > w * .43f && x < w * .53f) playing = !playing;
        else if (x < left && y > 105 && y < by) {
            int index = Math.max(0, Math.min(objects.length - 1, (int)((y - 106) / 23)));
            selected = objects[index];
        } else if (y > by + 24 && y < by + 48 && x < Math.max(left + 120, w * .34f)) {
            String[] tabs = {"Tous", "Modèles", "Textures", "Sons"};
            int index = Math.max(0, Math.min(3, (int)((x - 10) / 48)));
            tab = tabs[index];
        } else if (x > rightX) {
            // Inspector is currently a visual shell; editing controls are wired in a later step.
        } else {
            return false; // leave the central viewport touch stream to NativeActivity.
        }
        invalidate();
        return true;
    }
}
