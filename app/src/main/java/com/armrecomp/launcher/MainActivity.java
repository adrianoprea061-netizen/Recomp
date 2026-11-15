package com.armrecomp.launcher;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.opengl.GLSurfaceView;
import android.net.Uri;
import android.os.Bundle;
import android.os.Debug;
import android.os.Handler;
import android.os.Looper;
import android.os.StatFs;
import android.provider.OpenableColumns;
import android.view.View;
import android.widget.*;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import androidx.documentfile.provider.DocumentFile;
import java.io.*;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

public class MainActivity extends Activity {
    private static final int PICK_NSP=41, PICK_GAME_TREE=42, PICK_IMAGE=43;
    private final int bg=Color.rgb(10,16,20), panel=Color.rgb(18,30,27), muted=Color.rgb(177,190,178), accent=Color.rgb(48,164,119), gold=Color.rgb(226,190,91);
    private SharedPreferences prefs; private LinearLayout page; private TextView status; private Uri gameTree, nspUri, imageUri;
    private boolean useInPlace=true; private final ExecutorService io=Executors.newSingleThreadExecutor(); private final Handler main=new Handler(Looper.getMainLooper());
    private File libraryDir;

    @Override public void onCreate(Bundle b){ super.onCreate(b); getWindow().setStatusBarColor(bg); getWindow().setNavigationBarColor(bg); prefs=getSharedPreferences("launcher",MODE_PRIVATE); libraryDir=new File(getFilesDir(),"library"); libraryDir.mkdirs();
        String saved=prefs.getString("game_tree",null); if(saved!=null) gameTree=Uri.parse(saved); useInPlace=prefs.getBoolean("use_in_place",true); buildShell(); showGameFiles(); }
    @Override protected void onDestroy(){ io.shutdown(); super.onDestroy(); }
    private int dp(float v){return (int)(v*getResources().getDisplayMetrics().density+.5f);}
    private GradientDrawable shape(int c,int r){GradientDrawable d=new GradientDrawable();d.setColor(c);d.setCornerRadius(dp(r));d.setStroke(dp(1),Color.rgb(50,75,61));return d;}
    private TextView txt(String s,int size,int color,boolean bold){TextView t=new TextView(this);t.setText(s);t.setTextSize(size);t.setTextColor(color);if(bold)t.setTypeface(Typeface.DEFAULT,Typeface.BOLD);return t;}
    private Button btn(String s,boolean primary){Button b=new Button(this);b.setText(s);b.setAllCaps(false);b.setTextColor(primary?Color.rgb(7,24,17):Color.WHITE);b.setBackground(shape(primary?accent:panel,10));return b;}
    private void buildShell(){ScrollView sc=new ScrollView(this);sc.setBackgroundColor(bg);LinearLayout outer=new LinearLayout(this);outer.setOrientation(1);outer.setPadding(dp(18),dp(22),dp(18),dp(28));sc.addView(outer);setContentView(sc);
        outer.addView(txt("ARM64  •  ON-DEVICE RECOMP WORKSPACE",11,gold,true));TextView title=txt("ARM Recomp Launcher",27,Color.WHITE,true);title.setPadding(0,dp(8),0,dp(4));outer.addView(title);outer.addView(txt("Game files · runtime · diagnostics",13,muted,false));
        LinearLayout nav=new LinearLayout(this);nav.setPadding(0,dp(15),0,dp(14));outer.addView(nav);String[] labels={"Game Files","Library","Run","Diagnostics"};Runnable[] actions={()->showGameFiles(),()->showLibrary(),()->showRun(),()->showDiagnostics()};for(int i=0;i<labels.length;i++){final int k=i;Button b=btn(labels[i],i==0);LinearLayout.LayoutParams p=new LinearLayout.LayoutParams(0,dp(44),1);if(i>0)p.leftMargin=dp(5);nav.addView(b,p);b.setTextSize(11);b.setOnClickListener(v->actions[k].run());}
        page=new LinearLayout(this);page.setOrientation(1);outer.addView(page);}
    private void heading(String s){TextView t=txt(s,13,gold,true);t.setPadding(0,dp(12),0,dp(9));page.addView(t);}
    private void note(String s){TextView t=txt(s,12,muted,false);t.setPadding(dp(13),dp(12),dp(13),dp(12));t.setBackground(shape(panel,10));LinearLayout.LayoutParams p=new LinearLayout.LayoutParams(-1,-2);p.bottomMargin=dp(10);page.addView(t,p);}
    private void addButton(String s,boolean primary,Runnable r){Button b=btn(s,primary);page.addView(b,new LinearLayout.LayoutParams(-1,dp(48)));b.setOnClickListener(v->r.run());}
    private void setStatus(String s){if(status!=null)status.setText(s);else note(s);}

    private void showGameFiles(){status=null;page.removeAllViews();heading("GAME VERSION");Spinner versions=new Spinner(this);String[] vv={"1.4.3","1.4.2","1.4.1","1.3.2","1.2.1","1.1.2","1.0.0"};ArrayAdapter<String>a=new ArrayAdapter<>(this,android.R.layout.simple_spinner_item,vv);a.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);versions.setAdapter(a);versions.setSelection(Math.max(0,java.util.Arrays.asList(vv).indexOf(prefs.getString("game_version","1.4.3"))));versions.setBackground(shape(panel,8));page.addView(versions,new LinearLayout.LayoutParams(-1,dp(48)));versions.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener(){public void onItemSelected(android.widget.AdapterView<?>p,View v,int pos,long id){prefs.edit().putString("game_version",vv[pos]).apply();}public void onNothingSelected(android.widget.AdapterView<?>p){}});
        heading("YOUR COPY OF THE GAME");RadioGroup mode=new RadioGroup(this);mode.setOrientation(RadioGroup.HORIZONTAL);RadioButton copy=new RadioButton(this), inplace=new RadioButton(this);copy.setId(View.generateViewId());inplace.setId(View.generateViewId());copy.setText("Copy them");inplace.setText("Use them in place");copy.setTextColor(Color.WHITE);inplace.setTextColor(Color.WHITE);mode.addView(copy);mode.addView(inplace);mode.check(useInPlace?inplace.getId():copy.getId());page.addView(mode);copy.setOnClickListener(v->{useInPlace=false;prefs.edit().putBoolean("use_in_place",false).apply();});inplace.setOnClickListener(v->{useInPlace=true;prefs.edit().putBoolean("use_in_place",true).apply();});
        TextView chosen=txt("Game Files Folder\n"+(gameTree==null?"Not selected":gameTree.toString()),12,muted,false);chosen.setPadding(dp(10),dp(12),dp(10),dp(12));chosen.setBackground(shape(panel,8));page.addView(chosen);addButton("Choose game files folder",false,()->chooseTree());
        addButton("Set up game files",true,()->setupGameFiles());note("Use them in place avoids copying and requires the selected folder to remain accessible in its original location. Copy mode duplicates the selected folder into this app's private storage and requires enough free space. This screen does not decrypt or extract protected game content.");
        status=txt("Version profile: "+prefs.getString("game_version","1.4.3")+"\n"+(gameTree==null?"Select a game folder to continue.":"Folder permission saved."),12,muted,false);status.setPadding(dp(12),dp(12),dp(12),dp(12));status.setBackground(shape(panel,8));page.addView(status);
    }
    private void chooseTree(){Intent i=new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION|Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);startActivityForResult(i,PICK_GAME_TREE);}
    private void setupGameFiles(){if(gameTree==null){setStatus("Choose the game files folder first.");return;}if(useInPlace){prefs.edit().putString("configured_game_uri",gameTree.toString()).putBoolean("configured_in_place",true).apply();setStatus("Configured to use the selected folder in place. Keep its location and permission unchanged.");return;}
        setStatus("Copying game files into app storage. Keep the app open...");io.execute(()->{try{DocumentFile src=DocumentFile.fromTreeUri(this,gameTree);if(src==null||!src.isDirectory())throw new IOException("Selected folder is not accessible.");File dst=new File(getExternalFilesDir(null),"game-files");if(dst.exists())deleteTree(dst);if(!dst.mkdirs())throw new IOException("Could not create destination folder.");copyTree(src,dst);prefs.edit().putString("configured_game_path",dst.getAbsolutePath()).putBoolean("configured_in_place",false).apply();main.post(()->setStatus("Game files copied successfully to:\n"+dst.getAbsolutePath()));}catch(Exception e){main.post(()->setStatus("Copy failed: "+e.getMessage()));}});}
    private void copyTree(DocumentFile src,File dst)throws IOException{if(src.isDirectory()){if(!dst.exists()&&!dst.mkdirs())throw new IOException("Cannot create "+dst);for(DocumentFile child:src.listFiles()){String name=safe(child.getName());copyTree(child,new File(dst,name));}}else{try(InputStream in=getContentResolver().openInputStream(src.getUri());OutputStream out=new BufferedOutputStream(new FileOutputStream(dst))){if(in==null)throw new IOException("Cannot read "+src.getName());byte[]buf=new byte[1024*1024];int n;while((n=in.read(buf))!=-1)out.write(buf,0,n);}}}
    private String safe(String s){return s==null?"unnamed":s.replace("/","_").replace("\\","_");}
    private void deleteTree(File f){if(f.isDirectory()){File[]c=f.listFiles();if(c!=null)for(File x:c)deleteTree(x);}f.delete();}

    private void showLibrary(){status=null;page.removeAllViews();heading("GAME LIBRARY");addButton("Select NSP package",true,()->chooseNsp());addButton("Inspect selected NSP directory",false,()->inspectNsp());if(nspUri!=null)note("Selected: "+nspUri);else note("No NSP selected. NSP inspection reads PFS0 directory metadata only; it does not decrypt NCA payloads.");}
    private void chooseNsp(){Intent i=new Intent(Intent.ACTION_OPEN_DOCUMENT);i.addCategory(Intent.CATEGORY_OPENABLE);i.setType("*/*");i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION|Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);startActivityForResult(i,PICK_NSP);}
    private void inspectNsp(){if(nspUri==null){note("Choose an NSP first.");return;}setStatus("Opening NSP directory...");io.execute(()->{String out;try(android.os.ParcelFileDescriptor p=getContentResolver().openFileDescriptor(nspUri,"r")){out=p==null?"Cannot open file.":NativeBridge.loaded?NativeBridge.listPfs0(p.detachFd()):"Native library is not loaded.";}catch(Exception e){out="Inspection error: "+e.getMessage();}final String r=out;main.post(()->{page.removeAllViews();heading("NSP DIRECTORY REPORT");note(r);});});}
    private void showRun(){status=null;page.removeAllViews();heading("RECOMPILED GAME");int count=NativeBridge.loaded?NativeBridge.functionCount():0;note("Native library: "+(NativeBridge.loaded?"loaded":"not loaded")+"\nRegistered generated functions: "+count+"\nRuntime is game-specific; this is not a general NSP emulator.");addButton("Choose image.bin",false,()->chooseImage());addButton("Run recompiled image",true,()->runGame());addButton("Run native self-tests",false,()->{page.removeAllViews();heading("ENGINE SELF-TESTS");note(NativeBridge.loaded?NativeBridge.runSelfTests():"Native library unavailable.");});}
    private void chooseImage(){Intent i=new Intent(Intent.ACTION_OPEN_DOCUMENT);i.addCategory(Intent.CATEGORY_OPENABLE);i.setType("application/octet-stream");i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION|Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);startActivityForResult(i,PICK_IMAGE);}
    private void runGame(){if(!NativeBridge.loaded){note("Native library not loaded.");return;}int n=NativeBridge.functionCount();if(n==0){note("No generated functions linked. Prepare the authorized build inputs with the host-side recompiler, then rebuild the app with generated sources.");return;}File f=new File(getExternalFilesDir(null),"image.bin");if(!f.exists()){note("image.bin missing. Copy the prepared image to: "+f.getAbsolutePath());return;}setStatus("Running recompiled image...");io.execute(()->{String s=NativeBridge.runGame(f.getAbsolutePath(),0x08000000L);main.post(()->{page.removeAllViews();heading("RUN RESULT");note(s);});});}

    private void showDiagnostics(){status=null;page.removeAllViews();heading("DEVICE & PROCESS MEMORY");ActivityManager am=(ActivityManager)getSystemService(ACTIVITY_SERVICE);ActivityManager.MemoryInfo mi=new ActivityManager.MemoryInfo();am.getMemoryInfo(mi);Debug.MemoryInfo dm=new Debug.MemoryInfo();Debug.getMemoryInfo(dm);note("Device RAM total: "+fmt(mi.totalMem)+"\nDevice RAM available: "+fmt(mi.availMem)+"\nApp PSS: "+dm.getTotalPss()+" MiB\nLow-memory state: "+mi.lowMemory);
        heading("GRAPHICS API");boolean vk=getPackageManager().hasSystemFeature(PackageManager.FEATURE_VULKAN_HARDWARE_LEVEL);note("Vulkan hardware feature reported: "+vk+"\nOpenGL ES: queried by the live surface test below.\nThe app does not replace the phone's system GPU driver.");
        heading("LIVE SURFACE TIMING TEST");TextView glInfo=txt("Starting OpenGL ES surface...",12,muted,false);page.addView(glInfo);GLSurfaceView surface=new GLSurfaceView(this);surface.setEGLContextClientVersion(2);surface.setRenderer(new TimingRenderer(glInfo));surface.setRenderMode(GLSurfaceView.RENDERMODE_CONTINUOUSLY);page.addView(surface,new LinearLayout.LayoutParams(-1,dp(190)));
        heading("NATIVE RUNTIME");String nativeReport=NativeBridge.loaded?NativeBridge.runtimeDiagnostics():"Native library not loaded.";note(nativeReport);addButton("Refresh diagnostics",false,()->showDiagnostics());note("The surface test measures this diagnostic OpenGL surface, not game rendering or Vulkan performance. Guest memory ranges are virtual guest addresses, not physical RAM reservations.");}
    private String fmt(long b){return String.format(Locale.US,"%.2f GiB",b/(1024d*1024*1024));}
    private class TimingRenderer implements GLSurfaceView.Renderer{private final TextView target;private long last=0,windowStart=0,frames=0,worst=0;private float phase=0;private String renderer="";TimingRenderer(TextView t){target=t;}public void onSurfaceCreated(GL10 gl,EGLConfig c){renderer="GL vendor: "+gl.glGetString(GL10.GL_VENDOR)+"\nGL renderer: "+gl.glGetString(GL10.GL_RENDERER)+"\nGL version: "+gl.glGetString(GL10.GL_VERSION);gl.glClearColor(.02f,.10f,.07f,1);}public void onSurfaceChanged(GL10 gl,int w,int h){gl.glViewport(0,0,w,h);}public void onDrawFrame(GL10 gl){long now=System.nanoTime();if(last!=0){long d=now-last;worst=Math.max(worst,d);frames++;if(windowStart==0)windowStart=now;if(now-windowStart>1_000_000_000L){final String s=renderer+"\nFPS: "+frames+"\nWorst frame: "+(worst/1_000_000f)+" ms";main.post(()->target.setText(s));frames=0;worst=0;windowStart=now;}}last=now;phase+=.01f;gl.glClearColor(.025f+.025f*(float)Math.sin(phase),.12f,.075f,1);gl.glClear(GL10.GL_COLOR_BUFFER_BIT);}}

    @Override protected void onActivityResult(int request,int result,Intent data){super.onActivityResult(request,result,data);if(result!=RESULT_OK||data==null||data.getData()==null)return;Uri u=data.getData();int flags=data.getFlags()&(Intent.FLAG_GRANT_READ_URI_PERMISSION|Intent.FLAG_GRANT_WRITE_URI_PERMISSION);try{getContentResolver().takePersistableUriPermission(u,flags);}catch(Exception ignored){}
        if(request==PICK_GAME_TREE){gameTree=u;prefs.edit().putString("game_tree",u.toString()).apply();showGameFiles();}
        else if(request==PICK_NSP){nspUri=u;showLibrary();}
        else if(request==PICK_IMAGE){imageUri=u;io.execute(()->{try(InputStream in=getContentResolver().openInputStream(u);OutputStream out=new FileOutputStream(new File(getExternalFilesDir(null),"image.bin"))){if(in==null)throw new IOException("Cannot read image file");byte[]b=new byte[1024*1024];int n;while((n=in.read(b))!=-1)out.write(b,0,n);main.post(()->showRun());}catch(Exception e){main.post(()->{page.removeAllViews();heading("IMAGE IMPORT ERROR");note(e.getMessage());});}});}
    }
}
