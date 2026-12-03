// SPDX-License-Identifier: GPL-3.0-or-later
// Installed Linux desktop applications, launched by GIO without a host shell.
#include <gtk/gtk.h>
#include <gio/gdesktopappinfo.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>
#include "mnos-locale.h"
#include "toolkit.hpp"
#ifndef MNOS_CONVERT_PROGRAM
#define MNOS_CONVERT_PROGRAM "/usr/local/bin/mnos-convert"
#endif
enum Column {Icon,Name,Description,Id,Search,Category,Columns};
static GtkWidget *window,*search_entry,*status_label,*tree,*category_combo;
static GtkListStore *rows;
static GtkTreeModel *filtered;
static std::string search_text,selected_category="all";
static std::vector<GAppInfo *> applications;
static gulong paint_handler;
static void paint_ready(bool ready) {
    auto *surface=gtk_widget_get_window(window);
    if(!surface)return;
    const gulong value=ready?1:0;
    gdk_property_change(surface,gdk_atom_intern_static_string("_MNOS_GUI_PAINTED"),
        gdk_atom_intern_static_string("CARDINAL"),32,GDK_PROP_MODE_REPLACE,
        reinterpret_cast<const guchar *>(&value),1);
}
static bool valid_category(const std::string &id) {
    return id=="all"||id=="applications"||mnos_tools::category(id);
}
static std::string app_category(GAppInfo *app) {
    const char *value=G_IS_DESKTOP_APP_INFO(app)?g_desktop_app_info_get_categories(G_DESKTOP_APP_INFO(app)):nullptr;
    const std::string entries=";"+std::string(value?value:"");
    for(const auto &c:mnos_tools::categories)
        if(entries.find(std::string(";X-mnOS-")+c.id+";")!=std::string::npos)return c.id;
    return "applications";
}
static void update_count() {
    const auto count=std::to_string(gtk_tree_model_iter_n_children(filtered,nullptr))+" / "+std::to_string(applications.size())+
        mnos_text(" installed applications and tools"," 个已安装应用与工具");
    gtk_label_set_text(GTK_LABEL(status_label),count.c_str());
}
static void refilter() {gtk_tree_model_filter_refilter(GTK_TREE_MODEL_FILTER(filtered));update_count();}
static std::string fold(const char *text) {
    gchar *lower=g_utf8_casefold(text?text:"",-1);std::string result=lower?lower:"";g_free(lower);return result;
}
static void refresh() {
    for(auto *app:applications)g_object_unref(app);
    applications.clear();
    GList *all=g_app_info_get_all();
    for(auto *item=all;item;item=item->next) {
        auto *app=G_APP_INFO(item->data);
        if(g_app_info_should_show(app)&&g_app_info_get_id(app))applications.push_back(G_APP_INFO(g_object_ref(app)));
    }
    g_list_free_full(all,g_object_unref);
    std::sort(applications.begin(),applications.end(),[](auto *a,auto *b){return g_utf8_collate(g_app_info_get_display_name(a),g_app_info_get_display_name(b))<0;});
    if(!rows)return;
    gtk_list_store_clear(rows);
    for(auto *app:applications) {
        const auto *name=g_app_info_get_display_name(app),*id=g_app_info_get_id(app),*description=g_app_info_get_description(app);
        const auto category=app_category(app);
        const auto key=fold(name)+" "+fold(id)+" "+fold(description)+" "+category;
        GtkTreeIter row;gtk_list_store_append(rows,&row);
        gtk_list_store_set(rows,&row,Icon,g_app_info_get_icon(app),Name,name,Description,description?description:"",Id,id,Search,key.c_str(),Category,category.c_str(),-1);
    }
    update_count();
}
static void show() {
    gtk_widget_realize(window);
    paint_ready(false);
    /* Other X clients must see this reset before the IPC show reply; an old
     * completed frame is not evidence for a newly requested presentation. */
    gdk_display_sync(gtk_widget_get_display(window));
    auto *clock=gtk_widget_get_frame_clock(window);
    if(paint_handler)g_signal_handler_disconnect(clock,paint_handler);
    /* Mapping precedes the first GTK draw, substantially so on the software
     * CPU. Publish readiness only after that draw reaches the X server. */
    paint_handler=g_signal_connect_after(clock,"after-paint",G_CALLBACK(+[](GdkFrameClock *frame,gpointer){
        if(!gtk_widget_get_mapped(window))return;
        auto *surface=gtk_widget_get_window(window);
        gdk_window_raise(surface);
        gdk_window_focus(surface,GDK_CURRENT_TIME);
        paint_ready(true);
        gdk_display_sync(gdk_window_get_display(surface));
        g_signal_handler_disconnect(frame,paint_handler);paint_handler=0;
    }),nullptr);
    gtk_widget_show_all(window);gtk_window_present(GTK_WINDOW(window));
    gtk_widget_queue_draw(window);
}
static void message(const std::string &text) {gtk_label_set_text(GTK_LABEL(status_label),text.c_str());}
static void watch_child(GPid pid,const char *name,bool refresh_apps=false) {
    struct Child {std::string label;bool refresh_apps;};
    auto *context=new Child{name?name:"Application",refresh_apps};
    g_child_watch_add(pid,[](GPid child,gint status,gpointer data){
        auto *context=static_cast<Child *>(data);GError *error=nullptr;
        if(context->refresh_apps) {
            refresh();
            message(mnos_text("Package terminal closed. Application list refreshed.","软件包终端已关闭，应用列表已刷新。"));
        }
        if(!g_spawn_check_wait_status(status,&error)) {
            const std::string detail=context->label+": "+(error?error->message:"Application failed.");
            g_printerr("%s\n",detail.c_str());message(detail);show();g_clear_error(&error);
        }
        g_spawn_close_pid(child);delete context;
    },context);
}
static bool open_app(const std::string &id,std::string &error) {
    if(id.empty()||id.size()>255||id.find_first_of("/\\\r\n")!=std::string::npos){error="Invalid desktop ID.";return false;}
    // Refresh also supports a CLI request immediately after apt installs a new
    // application, before the file-monitor notification reaches the GTK loop.
    refresh();
    for(auto *app:applications)if(id==g_app_info_get_id(app)) {
        auto *context=gdk_display_get_app_launch_context(gdk_display_get_default());GError *failure=nullptr;
        const bool ok=G_IS_DESKTOP_APP_INFO(app)?g_desktop_app_info_launch_uris_as_manager(
            G_DESKTOP_APP_INFO(app),nullptr,G_APP_LAUNCH_CONTEXT(context),
            GSpawnFlags(G_SPAWN_SEARCH_PATH|G_SPAWN_DO_NOT_REAP_CHILD),nullptr,nullptr,
            [](GDesktopAppInfo *info,GPid pid,gpointer){watch_child(pid,g_app_info_get_display_name(G_APP_INFO(info)));},nullptr,&failure):
            g_app_info_launch(app,nullptr,G_APP_LAUNCH_CONTEXT(context),&failure);
        g_object_unref(context);
        if(!ok){error=failure?failure->message:"Application could not be started.";g_clear_error(&failure);return false;}
        message(std::string(mnos_text("Started: ","已启动："))+g_app_info_get_display_name(app));return true;
    }
    error="Application is not installed or has no visible desktop entry: "+id;return false;
}
static bool spawn(char **args,std::string &error,bool refresh_apps=false) {
    if(!args||!args[0]||!*args[0]){error="An executable is required.";return false;}
    GError *failure=nullptr;GPid pid=0;
    const bool ok=g_spawn_async(nullptr,args,nullptr,GSpawnFlags(G_SPAWN_SEARCH_PATH|G_SPAWN_DO_NOT_REAP_CHILD),nullptr,nullptr,&pid,&failure);
    if(ok)watch_child(pid,args[0],refresh_apps);
    if(!ok){error=failure?failure->message:"Cannot start application.";g_clear_error(&failure);}return ok;
}
static std::string dispatch(const std::string &command) {
    if(command=="show"){show();return "OK\nMNOS_GUI_READY\n";}
    if(command.compare(0,5,"show ")==0) {
        const auto id=command.substr(5);
        if(!valid_category(id))return "ERROR Unknown application category.\n";
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(category_combo),id.c_str());
        gtk_entry_set_text(GTK_ENTRY(search_entry),"");search_text.clear();refilter();
        show();return "OK\nMNOS_GUI_READY\n";
    }
    if(command=="hide"){gtk_widget_hide(window);return "OK\nMNOS_GUI_READY\n";}
    if(command=="status")return "OK\nMNOS_GUI_READY\n";
    if(command=="list"||command.compare(0,5,"list ")==0) {
        const auto category=command=="list"?"all":command.substr(5);
        if(!valid_category(category))return "ERROR Unknown application category.\n";
        refresh();std::string reply="OK\n";
        for(auto *app:applications)if(category=="all"||category==app_category(app))
            reply+=std::string(g_app_info_get_id(app))+"\t"+g_app_info_get_display_name(app)+"\n";
        return reply;
    }
    std::string error;
    if(command.compare(0,5,"open ")==0) {
        if(open_app(command.substr(5),error))return "OK\nApplication launch requested.\n";
    } else if(command.compare(0,4,"run ")==0) {
        gchar **args=nullptr;GError *failure=nullptr;
        // This parser only splits/quotes argv. It never expands variables,
        // substitutions or shell operators and does not execute /bin/sh.
        if(g_shell_parse_argv(command.c_str()+4,nullptr,&args,&failure)) {
            const bool ok=spawn(args,error);g_strfreev(args);if(ok)return "OK\nApplication launch requested.\n";
        } else {error=failure?failure->message:"Invalid application arguments.";g_clear_error(&failure);}
    } else error="Unknown desktop request.";
    return "ERROR "+error+"\n";
}
struct Request {
    GSocketConnection *connection;
    GCancellable *cancel=g_cancellable_new();
    std::array<char,512> input{};
    size_t used=0;
    guint timeout=0;
    std::string output;
    explicit Request(GSocketConnection *c):connection(G_SOCKET_CONNECTION(g_object_ref(c))){}
    ~Request(){if(timeout)g_source_remove(timeout);g_io_stream_close(G_IO_STREAM(connection),nullptr,nullptr);g_object_unref(connection);g_object_unref(cancel);}
};
static void write_done(GObject *object,GAsyncResult *result,gpointer data) {
    auto *r=static_cast<Request *>(data);GError *error=nullptr;
    g_output_stream_write_all_finish(G_OUTPUT_STREAM(object),result,nullptr,&error);g_clear_error(&error);delete r;
}
static void respond(Request *r,std::string output) {
    r->output=std::move(output);
    g_output_stream_write_all_async(g_io_stream_get_output_stream(G_IO_STREAM(r->connection)),r->output.data(),r->output.size(),G_PRIORITY_DEFAULT,r->cancel,write_done,r);
}
static void read_request(Request *r);
static void read_done(GObject *object,GAsyncResult *result,gpointer data) {
    auto *r=static_cast<Request *>(data);GError *error=nullptr;
    const auto n=g_input_stream_read_finish(G_INPUT_STREAM(object),result,&error);
    if(n<=0){g_clear_error(&error);delete r;return;}
    r->used+=size_t(n);
    const auto *newline=static_cast<const char *>(memchr(r->input.data(),'\n',r->used));
    if(newline) {
        // The short deadline protects incomplete requests. Desktop discovery
        // and GTK cold startup run on an interpreted CPU and may take longer;
        // do not cancel their response using the input deadline.
        if(r->timeout){g_source_remove(r->timeout);r->timeout=0;}
        r->timeout=g_timeout_add_seconds(120,[](gpointer data)->gboolean{auto *r=static_cast<Request *>(data);r->timeout=0;g_cancellable_cancel(r->cancel);return G_SOURCE_REMOVE;},r);
        const size_t size=size_t(newline-r->input.data());
        if(memchr(r->input.data(),0,size)||!g_utf8_validate(r->input.data(),gssize(size),nullptr))respond(r,"ERROR Invalid request encoding.\n");
        else respond(r,dispatch(std::string(r->input.data(),size)));
    } else if(r->used==r->input.size())respond(r,"ERROR Request is too long.\n");
    else read_request(r);
}
static void read_request(Request *r) {
    g_input_stream_read_async(g_io_stream_get_input_stream(G_IO_STREAM(r->connection)),r->input.data()+r->used,r->input.size()-r->used,G_PRIORITY_DEFAULT,r->cancel,read_done,r);
}
static gboolean incoming(GSocketService *,GSocketConnection *connection,GObject *,gpointer) {
    GError *error=nullptr;GCredentials *credentials=g_socket_get_credentials(g_socket_connection_get_socket(connection),&error);
    const bool allowed=credentials&&g_credentials_get_unix_user(credentials,&error)==getuid();
    if(credentials)g_object_unref(credentials);
    g_clear_error(&error);
    if(!allowed){g_io_stream_close(G_IO_STREAM(connection),nullptr,nullptr);return TRUE;}
    auto *r=new Request(connection);
    r->timeout=g_timeout_add_seconds(5,[](gpointer data)->gboolean{auto *r=static_cast<Request *>(data);r->timeout=0;g_cancellable_cancel(r->cancel);return G_SOURCE_REMOVE;},r);
    read_request(r);return TRUE;
}
static void activate_row(GtkTreeView *view,GtkTreePath *path,GtkTreeViewColumn *,gpointer) {
    GtkTreeIter row;auto *model=gtk_tree_view_get_model(view);
    if(!gtk_tree_model_get_iter(model,&row,path))return;
    gchar *id=nullptr;gtk_tree_model_get(model,&row,Id,&id,-1);std::string error;
    if(!open_app(id?id:"",error))message(error);
    g_free(id);
}
struct PackageDialog {GtkWidget *dialog,*source,*stack,*entry,*file,*detail;};
static constexpr int inspect_package_response=1;
static bool local_package(const PackageDialog &ui) {
    const auto *source=gtk_combo_box_get_active_id(GTK_COMBO_BOX(ui.source));
    return source&&!strcmp(source,"file");
}
static bool package_target(const PackageDialog &ui,std::string &target,std::string &error) {
    if(local_package(ui)) {
        gchar *filename=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(ui.file));
        target=filename?filename:"";g_free(filename);
        if(target.empty()) {error=mnos_text("Choose a .deb file from the Linux guest.","请选择 Linux 客体中的 .deb 文件。");return false;}
        struct stat st{};
        const bool control=std::any_of(target.begin(),target.end(),[](unsigned char c){return c<32||c==127;});
        if(!g_path_is_absolute(target.c_str())||control||target.size()<4||target.compare(target.size()-4,4,".deb")||
           lstat(target.c_str(),&st)||!S_ISREG(st.st_mode)||access(target.c_str(),R_OK)) {
            error=mnos_text("Choose a readable regular .deb file; symbolic links are not accepted.","请选择可读取的普通 .deb 文件，不接受符号链接。");return false;
        }
    } else {
        target=gtk_entry_get_text(GTK_ENTRY(ui.entry));
        const auto alpha=[](char c){return (c>='a'&&c<='z')||(c>='0'&&c<='9');};
        bool valid=target.size()>=2&&target.size()<=255&&alpha(target[0])&&target.back()!='-';
        for(char c:target)if(!alpha(c)&&c!='+'&&c!='-'&&c!='.')valid=false;
        if(!valid) {error=mnos_text("Enter one APT package name, for example firefox-esr.","请输入一个 APT 软件包名称，例如 firefox-esr。");return false;}
    }
    return true;
}
static void update_package_dialog(PackageDialog &ui) {
    const bool file=local_package(ui);
    gtk_stack_set_visible_child_name(GTK_STACK(ui.stack),file?"file":"apt");
    std::string target,error;const bool valid=package_target(ui,target,error);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(ui.dialog),GTK_RESPONSE_ACCEPT,valid);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(ui.dialog),inspect_package_response,file&&valid);
    gtk_label_set_text(GTK_LABEL(ui.detail),valid?mnos_text(
        "Package details, architecture checks, and installation confirmations appear in the terminal.",
        "软件包详情、架构检查和安装确认将在终端中显示。"):error.c_str());
}
static bool launch_package(const char *action,std::string &target,std::string &error) {
    // Each field remains one argv entry, including guest filenames with spaces
    // or shell punctuation. No shell parses package names or file paths.
    char *args[]={const_cast<char *>("/usr/bin/xterm"),const_cast<char *>("-hold"),const_cast<char *>("-T"),const_cast<char *>("mnOS packages"),
        const_cast<char *>("-e"),const_cast<char *>(MNOS_CONVERT_PROGRAM),const_cast<char *>(action),target.data(),nullptr};
    if(!spawn(args,error,true))return false;
    message(mnos_text("Package terminal opened. Follow its prompts; close it after reviewing the result.",
        "软件包终端已打开，请按提示操作；查看结果后关闭终端。"));return true;
}
static void install_package(GtkButton *,gpointer) {
    PackageDialog ui{};
    ui.dialog=gtk_dialog_new_with_buttons(mnos_text("Install Linux software","安装 Linux 软件"),GTK_WINDOW(window),GTK_DIALOG_MODAL,
        mnos_text("Cancel","取消"),GTK_RESPONSE_CANCEL,mnos_text("Inspect package","检查软件包"),inspect_package_response,
        mnos_text("Install","安装"),GTK_RESPONSE_ACCEPT,nullptr);
    gtk_window_set_default_size(GTK_WINDOW(ui.dialog),560,-1);gtk_widget_set_name(ui.dialog,"package-dialog");
    auto *box=gtk_dialog_get_content_area(GTK_DIALOG(ui.dialog));gtk_container_set_border_width(GTK_CONTAINER(box),18);gtk_box_set_spacing(GTK_BOX(box),12);
    auto *explanation=gtk_label_new(mnos_text("Install applications inside the Linux guest. Local files must already be in its filesystem.",
        "在 Linux 客体中安装应用。本地软件包必须已经位于客体文件系统中。"));
    gtk_label_set_line_wrap(GTK_LABEL(explanation),TRUE);gtk_label_set_xalign(GTK_LABEL(explanation),0);gtk_label_set_max_width_chars(GTK_LABEL(explanation),64);
    gtk_box_pack_start(GTK_BOX(box),explanation,FALSE,FALSE,0);
    ui.source=gtk_combo_box_text_new();gtk_widget_set_name(ui.source,"package-source");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(ui.source),"apt",mnos_text("APT package name","APT 软件包名称"));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(ui.source),"file",mnos_text("Local .deb file (Linux guest)","本地 .deb 文件（Linux 客体）"));
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(ui.source),"apt");gtk_box_pack_start(GTK_BOX(box),ui.source,FALSE,FALSE,0);
    ui.stack=gtk_stack_new();gtk_box_pack_start(GTK_BOX(box),ui.stack,FALSE,FALSE,0);
    ui.entry=gtk_entry_new();gtk_widget_set_name(ui.entry,"package-name");gtk_entry_set_placeholder_text(GTK_ENTRY(ui.entry),"firefox-esr");gtk_entry_set_max_length(GTK_ENTRY(ui.entry),255);
    gtk_stack_add_named(GTK_STACK(ui.stack),ui.entry,"apt");
    ui.file=gtk_file_chooser_button_new(mnos_text("Choose a Linux guest .deb file","选择 Linux 客体中的 .deb 文件"),GTK_FILE_CHOOSER_ACTION_OPEN);
    gtk_widget_set_name(ui.file,"package-file");gtk_file_chooser_set_local_only(GTK_FILE_CHOOSER(ui.file),TRUE);
    auto *filter=gtk_file_filter_new();gtk_file_filter_set_name(filter,mnos_text("Debian packages (*.deb)","Debian 软件包 (*.deb)"));gtk_file_filter_add_pattern(filter,"*.deb");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(ui.file),filter);gtk_stack_add_named(GTK_STACK(ui.stack),ui.file,"file");
    ui.detail=gtk_label_new("");gtk_widget_set_name(ui.detail,"package-detail");gtk_label_set_line_wrap(GTK_LABEL(ui.detail),TRUE);
    gtk_label_set_xalign(GTK_LABEL(ui.detail),0);gtk_label_set_max_width_chars(GTK_LABEL(ui.detail),64);gtk_box_pack_start(GTK_BOX(box),ui.detail,FALSE,FALSE,0);
    g_signal_connect(ui.source,"changed",G_CALLBACK(+[](GtkComboBox *,gpointer data){update_package_dialog(*static_cast<PackageDialog *>(data));}),&ui);
    g_signal_connect(ui.entry,"changed",G_CALLBACK(+[](GtkEditable *,gpointer data){update_package_dialog(*static_cast<PackageDialog *>(data));}),&ui);
    g_signal_connect(ui.file,"selection-changed",G_CALLBACK(+[](GtkFileChooser *,gpointer data){update_package_dialog(*static_cast<PackageDialog *>(data));}),&ui);
    gtk_widget_show_all(ui.dialog);update_package_dialog(ui);gtk_widget_grab_focus(ui.entry);
    for(;;) {
        const auto response=gtk_dialog_run(GTK_DIALOG(ui.dialog));
        if(response!=GTK_RESPONSE_ACCEPT&&response!=inspect_package_response)break;
        std::string target,error;
        if(!package_target(ui,target,error)||(response==inspect_package_response&&!local_package(ui))) {
            update_package_dialog(ui);continue;
        }
        const char *action=response==inspect_package_response?"inspect":local_package(ui)?"install":"apt";
        if(!launch_package(action,target,error)) {gtk_label_set_text(GTK_LABEL(ui.detail),error.c_str());continue;}
        break;
    }
    gtk_widget_destroy(ui.dialog);
}
int main(int argc,char **argv) {
    if(argc!=2||strcmp(argv[1],"--serve")){g_printerr("Usage: mnos-apps --serve (started by the Linux desktop session)\n");return 2;}
    if(!gtk_init_check(&argc,&argv)){g_printerr("No X11 display. Use mnos-gui show.\n");return 1;}
    const char *setting=getenv("MNOS_GUI_DIRECTORY");const std::string directory=setting?setting:"/run/mnos-gui";
    if(mkdir(directory.c_str(),0700)&&errno!=EEXIST){perror("desktop directory");return 1;}
    struct stat st{};
    if(lstat(directory.c_str(),&st)||!S_ISDIR(st.st_mode)||st.st_uid!=getuid()||(st.st_mode&0077))return 1;
    const int lock=open((directory+"/service.lock").c_str(),O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC,0600);
    if(lock<0||flock(lock,LOCK_EX|LOCK_NB))return 1;
    const auto socket=directory+"/socket";
    if(!lstat(socket.c_str(),&st)) {if(!S_ISSOCK(st.st_mode)||st.st_uid!=getuid())return 1;unlink(socket.c_str());}
    window=gtk_window_new(GTK_WINDOW_TOPLEVEL);gtk_window_set_title(GTK_WINDOW(window),mnos_text("mnOS Linux applications","mnOS Linux 应用"));
    gtk_window_set_default_size(GTK_WINDOW(window),820,500);
    g_object_set(gtk_settings_get_default(),"gtk-application-prefer-dark-theme",TRUE,nullptr);
    auto *box=gtk_box_new(GTK_ORIENTATION_VERTICAL,12);gtk_container_set_border_width(GTK_CONTAINER(box),18);gtk_container_add(GTK_CONTAINER(window),box);
    auto *bar=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10);gtk_box_pack_start(GTK_BOX(box),bar,FALSE,FALSE,0);
    category_combo=gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(category_combo),"all",mnos_text("All","全部"));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(category_combo),"applications",mnos_text("Applications","应用"));
    for(const auto &c:mnos_tools::categories)gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(category_combo),c.id,mnos_text(c.en,c.cn));
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(category_combo),"all");
    gtk_box_pack_start(GTK_BOX(bar),category_combo,FALSE,FALSE,0);
    search_entry=gtk_search_entry_new();gtk_entry_set_placeholder_text(GTK_ENTRY(search_entry),mnos_text("Search installed applications","搜索已安装的应用"));gtk_box_pack_start(GTK_BOX(bar),search_entry,TRUE,TRUE,0);
    auto *install=gtk_button_new_with_label(mnos_text("Install package","安装软件包"));gtk_box_pack_start(GTK_BOX(bar),install,FALSE,FALSE,0);
    auto *reload=gtk_button_new_with_label(mnos_text("Refresh","刷新"));gtk_box_pack_start(GTK_BOX(bar),reload,FALSE,FALSE,0);
    auto *scroll=gtk_scrolled_window_new(nullptr,nullptr);gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_AUTOMATIC,GTK_POLICY_AUTOMATIC);gtk_box_pack_start(GTK_BOX(box),scroll,TRUE,TRUE,0);
    rows=gtk_list_store_new(Columns,G_TYPE_ICON,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_STRING);
    filtered=gtk_tree_model_filter_new(GTK_TREE_MODEL(rows),nullptr);
    gtk_tree_model_filter_set_visible_func(GTK_TREE_MODEL_FILTER(filtered),[](GtkTreeModel *model,GtkTreeIter *row,gpointer)->gboolean {
        gchar *key=nullptr,*category=nullptr;gtk_tree_model_get(model,row,Search,&key,Category,&category,-1);
        const bool visible=(selected_category=="all"||(category&&selected_category==category))&&
            (search_text.empty()||(key&&std::string(key).find(search_text)!=std::string::npos));
        g_free(key);g_free(category);return visible;
    },nullptr,nullptr);
    tree=gtk_tree_view_new_with_model(filtered);gtk_container_add(GTK_CONTAINER(scroll),tree);gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tree),FALSE);
    auto *icon=gtk_cell_renderer_pixbuf_new();g_object_set(icon,"stock-size",GTK_ICON_SIZE_LARGE_TOOLBAR,"ypad",8,"xpad",8,nullptr);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tree),gtk_tree_view_column_new_with_attributes("",icon,"gicon",Icon,nullptr));
    auto *name=gtk_cell_renderer_text_new();g_object_set(name,"weight",600,"ypad",8,nullptr);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tree),gtk_tree_view_column_new_with_attributes("",name,"text",Name,nullptr));
    auto *description=gtk_cell_renderer_text_new();g_object_set(description,"ellipsize",PANGO_ELLIPSIZE_END,"xpad",18,nullptr);
    auto *details=gtk_tree_view_column_new_with_attributes("",description,"text",Description,nullptr);gtk_tree_view_column_set_expand(details,TRUE);gtk_tree_view_append_column(GTK_TREE_VIEW(tree),details);
    status_label=gtk_label_new("");gtk_label_set_xalign(GTK_LABEL(status_label),0);gtk_label_set_line_wrap(GTK_LABEL(status_label),TRUE);gtk_box_pack_start(GTK_BOX(box),status_label,FALSE,FALSE,0);
    g_signal_connect(window,"delete-event",G_CALLBACK(+[](GtkWidget *widget,GdkEvent *,gpointer)->gboolean{gtk_widget_hide(widget);return TRUE;}),nullptr);
    g_signal_connect(search_entry,"search-changed",G_CALLBACK(+[](GtkEntry *entry,gpointer){search_text=fold(gtk_entry_get_text(entry));refilter();}),nullptr);
    g_signal_connect(category_combo,"changed",G_CALLBACK(+[](GtkComboBox *combo,gpointer){const auto *id=gtk_combo_box_get_active_id(combo);selected_category=id?id:"all";refilter();}),nullptr);
    g_signal_connect(tree,"row-activated",G_CALLBACK(activate_row),nullptr);
    g_signal_connect(install,"clicked",G_CALLBACK(install_package),nullptr);
    g_signal_connect(reload,"clicked",G_CALLBACK(+[](GtkButton *,gpointer){refresh();}),nullptr);
    auto *monitor=g_app_info_monitor_get();g_signal_connect(monitor,"changed",G_CALLBACK(+[](GAppInfoMonitor *,gpointer){refresh();}),nullptr);
    refresh();
    auto *service=g_socket_service_new();auto *address=g_unix_socket_address_new(socket.c_str());GError *error=nullptr;
    if(!g_socket_listener_add_address(G_SOCKET_LISTENER(service),address,G_SOCKET_TYPE_STREAM,G_SOCKET_PROTOCOL_DEFAULT,nullptr,nullptr,&error)) {
        g_printerr("Cannot start application service: %s\n",error?error->message:"unknown error");g_clear_error(&error);return 1;
    }
    chmod(socket.c_str(),0600);g_object_unref(address);g_signal_connect(service,"incoming",G_CALLBACK(incoming),nullptr);g_socket_service_start(service);
    g_print("MNOS_GUI_SERVICE_READY\n");gtk_main();
    g_socket_service_stop(service);g_object_unref(service);g_object_unref(monitor);unlink(socket.c_str());close(lock);
    for(auto *app:applications)g_object_unref(app);
    g_object_unref(filtered);g_object_unref(rows);return 0;
}
