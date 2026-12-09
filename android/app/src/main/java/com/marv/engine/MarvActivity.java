package com.marv.engine;

import android.app.NativeActivity;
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
        SharedPreferences prefs = getSharedPreferences("marv_mcp", MODE_PRIVATE);
        String suppliedUrl = getIntent().getStringExtra("marv_mcp_url");
        String suppliedToken = getIntent().getStringExtra("marv_mcp_token");
        if (suppliedUrl != null) prefs.edit().putString("url", suppliedUrl).apply();
        if (suppliedToken != null) prefs.edit().putString("token", suppliedToken).apply();
        baseUrl = prefs.getString("url", "").trim().replaceAll("/+$", "");
        token = prefs.getString("token", "").trim();

        if (baseUrl.isEmpty() || token.isEmpty()) {
            Log.i(TAG, "Pont MCP inactif : configurez l'URL Worker et le jeton dans les preferences marv_mcp.");
            return;
        }
        if (!baseUrl.startsWith("https://")) {
            Log.e(TAG, "URL refusee : HTTPS est obligatoire.");
            return;
        }
        worker = Executors.newSingleThreadScheduledExecutor();
        worker.scheduleWithFixedDelay(this::pollOnce, 0, 2, TimeUnit.SECONDS);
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
