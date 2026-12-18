// LibreHaptics — helper Android BindService dla natywnych portów APK na Meta Quest
// Zgodny z LibreHaptics Player Lite v0.5.0+ (LoomBindService, android:exported="true").
// Licencja: MIT OR Apache-2.0
//
// UWAGA (Android 11+ / targetSdk >= 30):
// Dodaj w AndroidManifest.xml swojej gry:
//   <queries>
//       <package android:name="org.librehaptics.player.quest" />
//       <intent>
//           <action android:name="org.librehaptics.player.quest.BIND_LOOM_SERVICE" />
//       </intent>
//   </queries>
//
// WAŻNE: NIE wiąż bezpośrednio do LoomForegroundService (jest android:exported="false"!).
// Zawsze używaj akcji BIND_LOOM_SERVICE / LoomBindService.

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

    private final String gameId;
    private boolean bound = false;

    private final ServiceConnection connection = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder service) {
            Log.i(TAG, "Połączono z LibreHaptics :loom_service (ochrona OOM + auto-pack aktywne dla: " + gameId + ")");
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            Log.i(TAG, "Rozłączono z LibreHaptics :loom_service");
        }
    };

    /**
     * @param gameId Identyfikator gry zgodny z polem "id" w librehaptics-mod.json (np. "standalone-MyGame").
     */
    public LoomServiceBinder(String gameId) {
        this.gameId = (gameId != null) ? gameId.trim() : "";
    }

    /** Wywołuj w onCreate() i onResume() głównej Activity (wywołanie jest idempotentne). */
    public boolean bind(Context context) {
        if (bound || context == null) {
            return bound;
        }
        try {
            Intent intent = new Intent(LH_BIND_ACTION);
            intent.setComponent(new ComponentName(LH_PLAYER_PACKAGE, LH_BIND_SERVICE));
            if (!gameId.isEmpty()) {
                intent.putExtra(EXTRA_GAME_ID, gameId);
            }
            intent.putExtra(EXTRA_PACKAGE_NAME, context.getPackageName());

            bound = context.bindService(
                    intent,
                    connection,
                    Context.BIND_AUTO_CREATE | Context.BIND_IMPORTANT
            );
            if (!bound) {
                // Cicho odpinamy na wypadek częściowej rejestracji po stronie Androida
                try { context.unbindService(connection); } catch (Throwable ignored) { }
            }
            return bound;
        } catch (Throwable ignored) {
            // Player Lite niezainstalowany lub brak uprawnień — gra działa dalej normalnie
            bound = false;
            return false;
        }
    }

    /**
     * Wywołuj WYŁĄCZNIE w onDestroy() — nie w onPause()/onStop(), aby zachować ochronę OOM
     * i widoczny badge GAME: podczas chwilowej pauzy w menu Meta Quest.
     */
    public void unbind(Context context) {
        if (!bound || context == null) {
            return;
        }
        try {
            context.unbindService(connection);
        } catch (Throwable ignored) {
            // Ignorujemy wyścig przy zamykaniu aplikacji
        } finally {
            bound = false;
        }
    }

    public boolean isBound() {
        return bound;
    }
}
