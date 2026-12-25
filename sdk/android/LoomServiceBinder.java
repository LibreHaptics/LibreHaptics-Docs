// LibreHaptics - Android BindService helper for native APK ports on Meta Quest
// Compatible with LibreHaptics Player Lite v0.5.0+ (LoomBindService, android:exported="true").
// License: MIT OR Apache-2.0
//
// NOTE (Android 11+ / targetSdk >= 30):
// Add to your game's AndroidManifest.xml:
//   <queries>
//       <package android:name="org.librehaptics.player.quest" />
//       <intent>
//           <action android:name="org.librehaptics.player.quest.BIND_LOOM_SERVICE" />
//       </intent>
//   </queries>
//
// IMPORTANT: Do NOT bind directly to LoomForegroundService (it is android:exported="false"!).
// Always use the BIND_LOOM_SERVICE action / LoomBindService component.

package org.librehaptics.sdk;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.IBinder;
import android.util.Log;

public final class LoomServiceBinder {

    private static final String TAG                = "LibreHapticsBinder";
    private static final String LH_PLAYER_PACKAGE  = "org.librehaptics.player.quest";
    private static final String LH_BIND_SERVICE    = "org.librehaptics.player.quest.LoomBindService";
    private static final String LH_BIND_ACTION     = "org.librehaptics.player.quest.BIND_LOOM_SERVICE";
    private static final String EXTRA_GAME_ID      = "game_id";
    private static final String EXTRA_PACKAGE_NAME = "package_name";

    private final Object lock = new Object();
    private final String gameId;
    private volatile boolean bound = false;
    private Context boundContext = null;

    private final ServiceConnection connection = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder service) {
            Log.i(TAG, "Connected to LibreHaptics :loom_service (OOM protection + auto-pack active for: " + gameId + ")");
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            // Transient service process restart: Android keeps the binding active and reconnects automatically.
            Log.i(TAG, "Disconnected from LibreHaptics :loom_service (waiting for reconnect)");
        }

        @Override
        public void onBindingDied(ComponentName name) {
            // Permanent death of the binding (e.g. Player Lite updated/force-stopped):
            // release dead ServiceConnection so the next bind(context) call in onResume() can rebind cleanly.
            Log.w(TAG, "LibreHaptics :loom_service binding died; resetting state for next bind()");
            resetDeadBinding();
        }

        @Override
        public void onNullBinding(ComponentName name) {
            // Player Lite returned null IBinder (e.g. service declined bind); release so future bind() can retry.
            Log.w(TAG, "LibreHaptics :loom_service returned null binding; resetting state");
            resetDeadBinding();
        }
    };

    /**
     * @param gameId Game identifier matching the "id" field in librehaptics-mod.json (e.g. "standalone-MyGame").
     */
    public LoomServiceBinder(String gameId) {
        this.gameId = (gameId != null) ? gameId.trim() : "";
    }

    /** Call in onCreate() and onResume() of the main Activity (idempotent). */
    public boolean bind(Context context) {
        if (context == null) {
            return false;
        }
        synchronized (lock) {
            if (bound) {
                return true;
            }
            Context appCtx = context.getApplicationContext();
            Context targetCtx = (appCtx != null) ? appCtx : context;
            try {
                Intent intent = new Intent(LH_BIND_ACTION);
                intent.setComponent(new ComponentName(LH_PLAYER_PACKAGE, LH_BIND_SERVICE));
                if (!gameId.isEmpty()) {
                    intent.putExtra(EXTRA_GAME_ID, gameId);
                }
                intent.putExtra(EXTRA_PACKAGE_NAME, targetCtx.getPackageName());

                boolean ok = targetCtx.bindService(
                        intent,
                        connection,
                        Context.BIND_AUTO_CREATE | Context.BIND_IMPORTANT
                );
                if (ok) {
                    bound = true;
                    boundContext = targetCtx;
                    return true;
                }
                // Silently unbind in case Android partially registered the connection
                try { targetCtx.unbindService(connection); } catch (Throwable ignored) { }
                bound = false;
                boundContext = null;
                return false;
            } catch (Throwable ignored) {
                // Player Lite not installed or permission unavailable - game continues normally
                bound = false;
                boundContext = null;
                return false;
            }
        }
    }

    /**
     * Call ONLY in onDestroy() - not in onPause()/onStop() - to preserve OOM protection
     * and keep the GAME: badge visible while temporarily paused in the Meta Quest menu.
     */
    public void unbind(Context context) {
        synchronized (lock) {
            if (!bound) {
                return;
            }
            Context targetCtx = (boundContext != null) ? boundContext : context;
            bound = false;
            boundContext = null;
            if (targetCtx != null) {
                try {
                    targetCtx.unbindService(connection);
                } catch (Throwable ignored) {
                    // Ignore races during application shutdown
                }
            }
        }
    }

    public boolean isBound() {
        return bound;
    }

    private void resetDeadBinding() {
        synchronized (lock) {
            Context targetCtx = boundContext;
            bound = false;
            boundContext = null;
            if (targetCtx != null) {
                try {
                    targetCtx.unbindService(connection);
                } catch (Throwable ignored) {
                    // Best-effort cleanup of dead ServiceConnection
                }
            }
        }
    }
}
