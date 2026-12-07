package io.github.fomt.recomp;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.File;

public class ImportActivity extends Activity {
    static final String EXTRA_URI = "uri";
    static final String EXTRA_NAME = "name";

    private static final String TITLE_ID = "0100ED400EEC2000";

    TextView status;
    ProgressBar bar;
    Button back;
    final Handler ui = new Handler(Looper.getMainLooper());
    volatile boolean running;

    String t(String spanish, String english) {
        return Lang.t(spanish, english);
    }

    int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);

        getWindow().addFlags(
                WindowManager.LayoutParams.FLAG_FULLSCREEN
                | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
        );

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.rgb(8, 16, 24));

        int pad = dp(32);
        root.setPadding(pad, pad, pad, pad);

        TextView title = new TextView(this);
        title.setText("Story of Seasons: Friends of Mineral Town");
        title.setTextColor(Color.rgb(0, 212, 232));
        title.setTextSize(25);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        root.addView(title);

        TextView note = new TextView(this);
        note.setText(t(
                "Extrayendo los datos del juego. No cierres la aplicación.",
                "Unpacking game data. Keep the application open until it finishes."
        ));
        note.setTextColor(Color.LTGRAY);
        note.setTextSize(15);
        note.setPadding(0, dp(12), 0, dp(20));
        root.addView(note);

        bar = new ProgressBar(
                this, null, android.R.attr.progressBarStyleHorizontal
        );
        bar.setMax(1000);
        root.addView(bar, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(24)
        ));

        status = new TextView(this);
        status.setTextColor(Color.WHITE);
        status.setTextSize(16);
        status.setPadding(0, dp(14), 0, dp(14));
        root.addView(status);

        back = new Button(this);
        back.setAllCaps(false);
        back.setText(t("Volver", "Back"));
        back.setVisibility(View.GONE);
        back.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                finish();
            }
        });
        root.addView(back);

        setContentView(root);
        startImport();
    }

    @Override
    public void onBackPressed() {
        if (!running) {
            super.onBackPressed();
        }
    }

    private void startImport() {
        final String uriText = getIntent().getStringExtra(EXTRA_URI);
        final String name = getIntent().getStringExtra(EXTRA_NAME);

        if (uriText == null || name == null) {
            status.setText("Missing game file URI.");
            back.setVisibility(View.VISIBLE);
            return;
        }

        final Uri uri = Uri.parse(uriText);
        final File prod = Launcher.keysFile(this, "prod.keys");
        final File title = Launcher.keysFile(this, "title.keys");

        if (!prod.isFile() || prod.length() == 0) {
            status.setText("prod.keys is missing.");
            back.setVisibility(View.VISIBLE);
            return;
        }

        final File output = Launcher.dataDir();

        running = true;
        status.setText(t("Abriendo el archivo…", "Opening game file…"));

        new Thread(new Runnable() { @Override public void run() {
            int result = 1;
            String error = "";

            try (ParcelFileDescriptor gameFd =
                         getContentResolver().openFileDescriptor(uri, "r");
                 ParcelFileDescriptor prodFd =
                         ParcelFileDescriptor.open(prod, ParcelFileDescriptor.MODE_READ_ONLY)) {

                if (gameFd == null) {
                    throw new IllegalStateException("Cannot open game file");
                }

                boolean hasTitle = title.isFile() && title.length() > 0;

                ParcelFileDescriptor titleFd = hasTitle
                        ? ParcelFileDescriptor.open(
                                title, ParcelFileDescriptor.MODE_READ_ONLY)
                        : null;

                try {
                    String[] names;
                    int[] fds;

                    if (hasTitle) {
                        names = new String[] {
                                name, "prod.keys", "title.keys"
                        };
                        fds = new int[] {
                                gameFd.getFd(), prodFd.getFd(), titleFd.getFd()
                        };
                    } else {
                        names = new String[] {
                                name, "prod.keys"
                        };
                        fds = new int[] {
                                gameFd.getFd(), prodFd.getFd()
                        };
                    }

                    statusPost(t("Preparando la extracción…",
                            "Preparing extraction…"));

                    result = NativeImporter.run(
                            output.getAbsolutePath(),
                            names,
                            fds,
                            TITLE_ID,
                            false,
                            true,
                            new NativeImporter.Callback() {
                                @Override
                                public void progress(
                                        String phase,
                                        long done,
                                        long total,
                                        String item) {
                                    long safeTotal = Math.max(1, total);
                                    int value = (int) Math.min(
                                            1000,
                                            Math.max(0, done * 1000 / safeTotal)
                                    );

                                    ui.post(new Runnable() { @Override public void run() {
                                        if (bar != null) {
                                            bar.setProgress(value);
                                        }

                                        String message = phase;
                                        if (item != null && !item.isEmpty()) {
                                            message += ": " + item;
                                        }

                                        if (status != null) {
                                            status.setText(message);
                                        }
                                    } });
                                }

                                @Override
                                public void log(String line) {
                                    android.util.Log.i("FoMTImporter", line);
                                    appendImportLog(output, line);
                                }
                            }
                    );

                    if (result != 0) {
                        error = NativeImporter.lastError();
                    } else {
                        File mainOut = new File(output, "exefs/main");
                        File sdkOut = new File(output, "exefs/sdk");
                        File marker = new File(output, ".import/complete");
                        File romfs = new File(output, "extract/romfs");
                        StringBuilder missing = new StringBuilder();
                        if (!mainOut.isFile() || mainOut.length() == 0) missing.append(" exefs/main");
                        if (!sdkOut.isFile() || sdkOut.length() == 0) missing.append(" exefs/sdk");
                        if (!marker.isFile() || marker.length() == 0) missing.append(" .import/complete");
                        if (!romfs.isDirectory()) missing.append(" extract/romfs");
                        if (missing.length() > 0) {
                            result = 2;
                            error = "Importer returned success, but required output is missing:" + missing;
                            appendImportLog(output, error);
                        } else {
                            appendImportLog(output, "verified output: exefs/main=" + mainOut.length()
                                    + ", exefs/sdk=" + sdkOut.length() + ", RomFS directory present");
                        }
                    }
                } finally {
                    if (titleFd != null) {
                        titleFd.close();
                    }
                }

            } catch (Exception e) {
                error = String.valueOf(e.getMessage());
                result = 1;
            }

            final int rc = result;
            final String message = error;

            ui.post(new Runnable() { @Override public void run() {
                running = false;
                back.setVisibility(View.VISIBLE);

                if (rc == 0) {
                    bar.setProgress(1000);
                    status.setText(t(
                            "Extracción verificada. Iniciando el juego…",
                            "Unpack verified. Launching the game…"
                    ));
                    setResult(RESULT_OK);
                    finish();
                } else {
                    status.setText(t(
                            "Error al extraer: ",
                            "Unpacking failed: "
                    ) + message);
                }
            } });
        } }, "fomt-import").start();
    }

    private void appendImportLog(File output, String line) {
        try {
            if (!output.isDirectory() && !output.mkdirs()) return;
            try (java.io.FileWriter writer = new java.io.FileWriter(new File(output, "nximport.log"), true)) {
                writer.write(line);
                writer.write('\n');
            }
        } catch (Exception e) {
            android.util.Log.w("FoMTImporter", "Could not write importer log", e);
        }
    }

    private void statusPost(String message) {
        ui.post(new Runnable() { @Override public void run() {
            if (status != null) {
                status.setText(message);
            }
        } });
    }
}
