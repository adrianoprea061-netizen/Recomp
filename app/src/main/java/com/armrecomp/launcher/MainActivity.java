package com.armrecomp.launcher;

import android.app.Activity;
import android.os.Bundle;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.database.Cursor;
import android.provider.OpenableColumns;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Spinner;
import android.widget.ArrayAdapter;
import android.widget.AdapterView;
import android.graphics.Typeface;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.content.pm.PackageManager;
import java.io.File;
import java.io.InputStream;
import java.io.FileOutputStream;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public class MainActivity extends Activity {
    private static final int PICK_NSP = 42;
    private static final int PICK_GAME_FOLDER = 43;
    private LinearLayout page;
    private TextView status;
    private String statusText = "Ready. Import your own files or choose an extracted game folder.";
    private File gamesDir;
    private SharedPreferences prefs;
    private final ExecutorService io = Executors.newSingleThreadExecutor();

    private final int bg = Color.rgb(13,16,23);
    private final int panel = Color.rgb(24,31,43);
    private final int muted = Color.rgb(170,184,202);
    private final int accent = Color.rgb(75,151,235);

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        gamesDir = new File(getFilesDir(), "game-library");
        if (!gamesDir.exists()) gamesDir.mkdirs();
        prefs = getSharedPreferences("launcher-settings", MODE_PRIVATE);
        buildShell();
        showLibrary();
    }

    @Override protected void onDestroy() { super.onDestroy(); io.shutdown(); }
    private int dp(float v) { return (int)(v * getResources().getDisplayMetrics().density + 0.5f); }
    private GradientDrawable shape(int color, int radius) {
        GradientDrawable d = new GradientDrawable(); d.setColor(color); d.setCornerRadius(dp(radius)); return d;
    }
    private TextView text(String value, int size, int color, boolean bold) {
        TextView t = new TextView(this); t.setText(value); t.setTextSize(size); t.setTextColor(color);
        if (bold) t.setTypeface(Typeface.DEFAULT, Typeface.BOLD); return t;
    }
    private Button button(String value) {
        Button b = new Button(this); b.setText(value); b.setTextColor(Color.WHITE); b.setAllCaps(false);
        b.setBackground(shape(accent, 12)); return b;
    }
    private void buildShell() {
        ScrollView scroll = new ScrollView(this); scroll.setBackgroundColor(bg);
        LinearLayout outer = new LinearLayout(this); outer.setOrientation(LinearLayout.VERTICAL);
        outer.setPadding(dp(18), dp(25), dp(18), dp(28)); scroll.addView(outer); setContentView(scroll);
        outer.addView(text("ANDROID  •  ARM64 WORKSPACE", 11, Color.rgb(117,190,255), true));
        TextView title = text("ARM Recomp Launcher", 27, Color.WHITE, true); title.setPadding(0,dp(7),0,dp(3)); outer.addView(title);
        outer.addView(text("Game library · recompilation setup · graphics preferences", 13, muted, false));
        LinearLayout nav = new LinearLayout(this); nav.setOrientation(LinearLayout.HORIZONTAL); nav.setPadding(0,dp(18),0,dp(14)); outer.addView(nav);
        Button lib = navButton("Library"), build = navButton("Build"), settings = navButton("Settings");
        nav.addView(lib, new LinearLayout.LayoutParams(0,dp(44),1));
        LinearLayout.LayoutParams np = new LinearLayout.LayoutParams(0,dp(44),1); np.leftMargin=dp(6); nav.addView(build,np);
        np = new LinearLayout.LayoutParams(0,dp(44),1); np.leftMargin=dp(6); nav.addView(settings,np);
        page = new LinearLayout(this); page.setOrientation(LinearLayout.VERTICAL); outer.addView(page);
        lib.setOnClickListener(v -> showLibrary()); build.setOnClickListener(v -> showBuild()); settings.setOnClickListener(v -> showSettings());
    }
    private Button navButton(String value) {
        Button b = new Button(this); b.setText(value); b.setAllCaps(false); b.setTextColor(Color.WHITE); b.setTextSize(13);
        b.setBackground(shape(Color.rgb(35,46,62),10)); return b;
    }
    private void heading(String s) { TextView t=text(s,13,Color.rgb(150,174,201),true); t.setPadding(0,dp(10),0,dp(10)); page.addView(t); }
    private void note(String s) { TextView t=text(s,12,muted,false); t.setPadding(dp(13),dp(12),dp(13),dp(12)); t.setBackground(shape(Color.rgb(27,34,46),11)); LinearLayout.LayoutParams p=new LinearLayout.LayoutParams(-1,-2); p.bottomMargin=dp(12); page.addView(t,p); }
    private void addGap(int h) { View v=new View(this); page.addView(v,new LinearLayout.LayoutParams(1,dp(h))); }

    private void showLibrary() {
        page.removeAllViews();
        heading("GAME LIBRARY");
        Button importBtn=button("Import NSP package"); page.addView(importBtn,new LinearLayout.LayoutParams(-1,dp(52))); importBtn.setOnClickListener(v -> chooseNsp());
        addGap(9);
        Button folderBtn=navButton("Select extracted game folder (exefs + romfs)"); page.addView(folderBtn,new LinearLayout.LayoutParams(-1,dp(48))); folderBtn.setOnClickListener(v -> chooseGameFolder());
        status = text(statusText,12,muted,false); status.setPadding(dp(12),dp(10),dp(12),dp(10)); status.setBackground(shape(Color.rgb(27,34,46),10)); LinearLayout.LayoutParams stp=new LinearLayout.LayoutParams(-1,-2); stp.topMargin=dp(9); page.addView(status,stp);
        note("NSP reader integrated: the app reads the public PFS0 directory, lists package entries and identifies NCA/ticket files without decrypting them. Encrypted NCA contents remain opaque. Static recompilation still requires compatible, lawfully prepared executable inputs and a game-specific native engine.");
        heading("IMPORTED PACKAGES");
        refreshLibrary();
    }
    private void showBuild() {
        page.removeAllViews(); heading("RECOMPILATION WORKSPACE");
        note("The integrated NSP reader can inspect the package directory and report its NCA entries. It does not decrypt protected content. A real static recompiler is game- and version-specific: it translates supported executable inputs into native code and links them with the matching runtime. A generic NSP-to-ARM64 compiler does not exist.");
        TextView engine=text("ENGINE STATUS\nNot connected — this launcher package currently contains no game-specific recompiler binary or runtime.",13,Color.rgb(255,207,135),true);
        engine.setPadding(dp(14),dp(14),dp(14),dp(14)); engine.setBackground(shape(Color.rgb(55,43,27),12)); page.addView(engine);
        addGap(14);
        Button choose=button("Choose extracted game folder"); page.addView(choose,new LinearLayout.LayoutParams(-1,dp(50))); choose.setOnClickListener(v -> chooseGameFolder());
        addGap(8);
        Button compile=navButton("Check build requirements"); page.addView(compile,new LinearLayout.LayoutParams(-1,dp(48))); compile.setOnClickListener(v -> {
            String folder=prefs.getString("game_folder", "");
            if (folder.isEmpty()) statusMessage("Select your extracted game folder first.");
            else statusMessage("Folder saved. Compilation is not available until a compatible game-specific recompiler/runtime is integrated into this project. No fake build will be started.");
        });
        addGap(12);
        note("Build pipeline target: validate a supported game/version profile → supply accessible executable inputs → generate or consume native C/C++ → compile for arm64-v8a → link the matching game-specific runtime. The NSP reader is integrated, but this launcher does not yet contain the BOTW recompiler/runtime itself; it will not claim a successful game build until that engine is linked.");
        status = text(statusText,12,muted,false); status.setPadding(dp(12),dp(10),dp(12),dp(10)); status.setBackground(shape(Color.rgb(27,34,46),10));
        page.addView(status);
    }
    private void showSettings() {
        page.removeAllViews(); heading("GRAPHICS & PERFORMANCE");
        addSpinner("Internal resolution scale", "resolution", new String[]{"0.50x","0.67x","0.75x","0.85x","1.00x","1.25x","1.50x","2.00x"}, "1.00x");
        addSpinner("Output resolution preference", "output", new String[]{"Device default","1280 × 720","1600 × 900","1920 × 1080"}, "Device default");
        addSpinner("Frame-rate limit", "fps", new String[]{"30 FPS","40 FPS","45 FPS","60 FPS","90 FPS","120 FPS","Uncapped"}, "60 FPS");
        addSpinner("Upscaling preference", "upscaler", new String[]{"Off","FSR 1 (runtime required)","Snapdragon GSR (runtime required)"}, "Off");
        addSpinner("Anti-aliasing preference", "aa", new String[]{"Off","FXAA","SMAA (runtime required)"}, "Off");
        heading("NATIVE BUILD");
        addSpinner("Compiler optimization", "optimization", new String[]{"Balanced (-O2)","Maximum (-O3)","Debug (-O0)"}, "Balanced (-O2)");
        addSpinner("Build worker threads", "workers", new String[]{"Auto","1 thread","2 threads","3 threads","4 threads"}, "Auto");
        addSpinner("Native target", "target", new String[]{"ARM64-v8a (Android)"}, "ARM64-v8a (Android)");
        heading("VULKAN DRIVER");
        addSpinner("Driver preference", "driver", new String[]{"System driver (default)","Mesa Turnip (requires compatible runtime integration)"}, "System driver (default)");
        TextView vulkan=text("Vulkan feature: " + (getPackageManager().hasSystemFeature(PackageManager.FEATURE_VULKAN_HARDWARE_LEVEL) ? "hardware feature reported" : "not reported by Android package manager"),12,muted,false);
        vulkan.setPadding(dp(12),dp(10),dp(12),dp(10)); page.addView(vulkan);
        note("These preferences are saved locally. Resolution, upscaling, frame pacing and driver selection will only affect gameplay after a compatible native renderer/runtime is integrated. Android does not let an ordinary app replace the system GPU driver by itself; a runtime-specific driver loader is required for optional drivers such as Turnip.");
        heading("DEVICE");
        note("Target profile: Android ARM64. Your Poco F7 uses a Snapdragon 8s Gen 4 platform. Actual supported Vulkan features and driver compatibility must be checked on the device at runtime.");
    }
    private void addSpinner(String label, String key, String[] values, String defaultValue) {
        TextView l=text(label,13,Color.WHITE,true); l.setPadding(0,dp(8),0,dp(5)); page.addView(l);
        Spinner s=new Spinner(this); ArrayAdapter<String> a=new ArrayAdapter<>(this,android.R.layout.simple_spinner_item,values); a.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item); s.setAdapter(a);
        String saved=prefs.getString(key,defaultValue); int selected=0; for(int i=0;i<values.length;i++) if(values[i].equals(saved)) selected=i; s.setSelection(selected);
        s.setBackground(shape(Color.rgb(31,41,56),9)); page.addView(s,new LinearLayout.LayoutParams(-1,dp(48)));
        s.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener(){ public void onItemSelected(AdapterView<?> p,View v,int pos,long id){ prefs.edit().putString(key,values[pos]).apply(); } public void onNothingSelected(AdapterView<?> p){} });
    }
    private void statusMessage(String message) {
        statusText = message;
        if (status != null) status.setText(message);
    }
    private void chooseNsp() {
        Intent i=new Intent(Intent.ACTION_OPEN_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("*/*");
        i.putExtra(Intent.EXTRA_MIME_TYPES,new String[]{"application/octet-stream","application/x-nintendo-switch-nsp"});
        startActivityForResult(i,PICK_NSP);
    }
    private void chooseGameFolder() {
        Intent i=new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE); i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION|Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(i,PICK_GAME_FOLDER);
    }
    @Override protected void onActivityResult(int requestCode,int resultCode,Intent data) {
        super.onActivityResult(requestCode,resultCode,data);
        if(resultCode!=RESULT_OK||data==null||data.getData()==null) return;
        Uri uri=data.getData();
        if(requestCode==PICK_GAME_FOLDER) {
            try { getContentResolver().takePersistableUriPermission(uri,Intent.FLAG_GRANT_READ_URI_PERMISSION); } catch(Exception ignored) {}
            prefs.edit().putString("game_folder",uri.toString()).apply();
            statusMessage("Game folder selected. A compatible engine is still required to validate and compile its contents.");
            if(page!=null) showBuild();
            return;
        }
        if(requestCode!=PICK_NSP) return;
        String name=displayName(uri);
        if(!name.toLowerCase(Locale.ROOT).endsWith(".nsp")) { statusMessage("Choose a file with the .nsp extension."); return; }
        statusMessage("Importing " + name + "…");
        io.execute(() -> {
            File out = null;
            boolean copied = false;
            try {
                String safe=name.replaceAll("[^A-Za-z0-9._-]","_"); out=new File(gamesDir,System.currentTimeMillis()+"_"+safe);
                try(InputStream in=getContentResolver().openInputStream(uri); FileOutputStream fos=new FileOutputStream(out)) {
                    if(in==null) throw new Exception("Cannot open selected file"); byte[] buf=new byte[1024*1024]; int n; while((n=in.read(buf))!=-1) fos.write(buf,0,n);
                }
                copied = true;
                NspPfs0Reader.Result packageInfo = NspPfs0Reader.read(out);
                String parsedSummary = packageInfo.summary + " · " + size(packageInfo.totalPayloadBytes) + " listed";
                runOnUiThread(() -> { statusMessage("Imported " + name + " · " + parsedSummary + ". NCA payloads were not decrypted."); if(page!=null) showLibrary(); });
            } catch(Exception e) {
                final boolean fileCopied = copied;
                final String message = fileCopied
                    ? "File copied, but its PFS0 directory could not be read: " + e.getMessage() + " The package remains in your library."
                    : "Import failed: " + e.getMessage();
                runOnUiThread(() -> { statusMessage(message); if(page!=null) showLibrary(); });
            }
        });
    }
    private String displayName(Uri uri) {
        String result="game.nsp";
        try(Cursor c=getContentResolver().query(uri,null,null,null,null)) { if(c!=null&&c.moveToFirst()){int ix=c.getColumnIndex(OpenableColumns.DISPLAY_NAME);if(ix>=0)result=c.getString(ix);} } catch(Exception ignored) {}
        return result;
    }
    private String size(long bytes) {
        if(bytes>=1024L*1024*1024)return String.format(Locale.US,"%.2f GB",bytes/(1024d*1024*1024));
        if(bytes>=1024L*1024)return String.format(Locale.US,"%.1f MB",bytes/(1024d*1024));
        return String.format(Locale.US,"%.1f KB",bytes/1024d);
    }
    private void refreshLibrary() {
        File[] files=gamesDir.listFiles();
        if(files==null||files.length==0){ TextView empty=text("No packages imported yet.",14,muted,false); empty.setPadding(dp(14),dp(18),dp(14),dp(18)); empty.setBackground(shape(panel,12)); page.addView(empty); return; }
        for(File f:files){
            LinearLayout card=new LinearLayout(this); card.setOrientation(LinearLayout.VERTICAL); card.setPadding(dp(14),dp(13),dp(14),dp(13)); card.setBackground(shape(panel,12));
            card.addView(text(f.getName(),14,Color.WHITE,true)); card.addView(text("NSP package · "+size(f.length())+" · stored locally only",12,muted,false));
            LinearLayout.LayoutParams p=new LinearLayout.LayoutParams(-1,-2); p.bottomMargin=dp(9); page.addView(card,p);
        }
    }
}
