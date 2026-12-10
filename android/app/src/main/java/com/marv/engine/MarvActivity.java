package com.marv.engine;

import android.app.NativeActivity;
import android.app.AlertDialog;
import android.text.InputType;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.view.ViewGroup;
import android.content.SharedPreferences;
import android.os.Bundle;
import android.util.Log;

import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

public final class MarvActivity extends NativeActivity {
    private static final String TAG = "MarvMCP";
    private ScheduledExecutorService worker;
    private volatile boolean stopped = false;
    private String baseUrl = "";
    private String token = "";

    private static native void nativeOnMarvCommand(String id, String type, String payloadJson);
    private static native String nativeTakeMarvResult();

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        // NativeActivity keeps the Vulkan surface as the content; this view adds editor panels above it.
        addContentView(new EditorOverlayView(this), new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        SharedPreferences prefs = getSharedPreferences("marv_mcp", MODE_PRIVATE);
        String suppliedUrl = getIntent().getStringExtra("marv_mcp_url");
        String suppliedToken = getIntent().getStringExtra("marv_mcp_token");
        if (suppliedUrl != null) prefs.edit().putString("url", suppliedUrl).apply();
        if (suppliedToken != null) prefs.edit().putString("token", suppliedToken).apply();
        baseUrl = prefs.getString("url", "").trim().replaceAll("/+$", "");
        token = prefs.getString("token", "").trim();

        if (baseUrl.isEmpty() || token.isEmpty()) {
            showBridgeSetup(prefs);
            return;
        }
        if (!baseUrl.startsWith("https://")) {
            Log.e(TAG, "URL refusee : HTTPS est obligatoire.");
            return;
        }
        worker = Executors.newSingleThreadScheduledExecutor();
        worker.scheduleWithFixedDelay(this::pollOnce, 2, 2, TimeUnit.SECONDS);
    }


    private void showBridgeSetup(SharedPreferences prefs) {
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (16 * getResources().getDisplayMetrics().density);
        layout.setPadding(pad, pad, pad, pad);
        EditText urlField = new EditText(this);
        urlField.setSingleLine(true);
        urlField.setHint("https://marv-mcp-cloud.<worker>.workers.dev");
        urlField.setInputType(InputType.TYPE_TEXT_VARIATION_URI);
        EditText tokenField = new EditText(this);
        tokenField.setSingleLine(true);
        tokenField.setHint("MARV_API_TOKEN");
        tokenField.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        layout.addView(urlField);
        layout.addView(tokenField);
        new AlertDialog.Builder(this)
            .setTitle("Connexion Marv MCP")
            .setMessage("Entrez l'adresse HTTPS du Worker Cloudflare et le jeton configuré sur Cloudflare. Vous pourrez configurer cela après le déploiement du serveur.")
            .setView(layout)
            .setPositiveButton("Enregistrer", (dialog, which) -> {
                String url = urlField.getText().toString().trim().replaceAll("/+$", "");
                String secret = tokenField.getText().toString().trim();
                if (url.startsWith("https://") && !secret.isEmpty()) {
                    prefs.edit().putString("url", url).putString("token", secret).apply();
                    baseUrl = url;
                    token = secret;
                    if (worker == null) {
                        worker = Executors.newSingleThreadScheduledExecutor();
                        worker.scheduleWithFixedDelay(this::pollOnce, 0, 2, TimeUnit.SECONDS);
                    }
                } else {
                    Log.w(TAG, "Configuration ignoree : URL HTTPS et jeton requis.");
                }
            })
            .setNegativeButton("Plus tard", null)
            .show();
    }

    private JSONObject request(String path, String method, JSONObject body) throws Exception {
        HttpURLConnection c = (HttpURLConnection) new URL(baseUrl + path).openConnection();
        c.setRequestMethod(method);
        c.setConnectTimeout(5000);
        c.setReadTimeout(5000);
        c.setRequestProperty("Authorization", "Bearer " + token);
        c.setRequestProperty("Accept", "application/json");
        if (body != null) {
            c.setDoOutput(true);
            c.setRequestProperty("Content-Type", "application/json; charset=utf-8");
            byte[] bytes = body.toString().getBytes(StandardCharsets.UTF_8);
            try (OutputStream out = c.getOutputStream()) { out.write(bytes); }
        }
        int status = c.getResponseCode();
        InputStream stream = status >= 200 && status < 300 ? c.getInputStream() : c.getErrorStream();
        StringBuilder text = new StringBuilder();
        if (stream != null) {
            try (BufferedReader reader = new BufferedReader(new InputStreamReader(stream, StandardCharsets.UTF_8))) {
                String line;
                while ((line = reader.readLine()) != null) text.append(line);
            }
        }
        c.disconnect();
        if (status < 200 || status >= 300) throw new IllegalStateException("HTTP " + status + ": " + text);
        return text.length() == 0 ? new JSONObject() : new JSONObject(text.toString());
    }

    private void pollOnce() {
        if (stopped) return;
        try {
            request("/device/heartbeat", "POST", new JSONObject());
            JSONObject next = request("/device/next", "GET", null);
            JSONObject command = next.optJSONObject("command");
            if (command != null) {
                nativeOnMarvCommand(command.optString("id"), command.optString("type"),
                        command.optJSONObject("payload") == null ? "{}" : command.getJSONObject("payload").toString());
            }
            // Native side returns only results already produced by the engine thread.
            for (int i = 0; i < 8; i++) {
                String result = nativeTakeMarvResult();
                if (result == null || result.isEmpty()) break;
                request("/device/result", "POST", new JSONObject(result));
            }
        } catch (Exception e) {
            Log.w(TAG, "Connexion MCP indisponible: " + e.getMessage());
        }
    }

    @Override protected void onDestroy() {
        stopped = true;
        if (worker != null) worker.shutdownNow();
        super.onDestroy();
    }
}
