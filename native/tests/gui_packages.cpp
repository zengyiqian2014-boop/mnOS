// SPDX-License-Identifier: GPL-3.0-or-later
// Drive the real GTK dialog and real held xterm; the package bridge alone is a
// compiled probe, so these tests never alter the host or guest package database.
#define main mnos_application_service_main
#include "../guest/app-center.cpp"
#undef main
#include <X11/Xlib.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <thread>
namespace fs=std::filesystem;
static std::string test_base;
static void check(bool ok,const char *reason){if(!ok)throw std::runtime_error(reason);}
static std::string read_file(const std::string &path){std::ifstream file(path);return {std::istreambuf_iterator<char>(file),{}};}
static void events(){while(g_main_context_iteration(nullptr,FALSE)){};}
static bool until(const std::function<bool()> &predicate) {
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    do {events();if(predicate())return true;std::this_thread::sleep_for(std::chrono::milliseconds(20));}while(std::chrono::steady_clock::now()<deadline);
    return false;
}
static GtkWidget *named(GtkWidget *parent,const char *name) {
    if(!strcmp(gtk_widget_get_name(parent),name))return parent;
    if(!GTK_IS_CONTAINER(parent))return nullptr;
    auto *children=gtk_container_get_children(GTK_CONTAINER(parent));GtkWidget *result=nullptr;
    for(auto *child=children;child&&!result;child=child->next)result=named(GTK_WIDGET(child->data),name);
    g_list_free(children);return result;
}
static GtkWidget *package_dialog() {
    auto *windows=gtk_window_list_toplevels();GtkWidget *result=nullptr;
    for(auto *item=windows;item&&!result;item=item->next)if(gtk_widget_get_visible(GTK_WIDGET(item->data)))result=named(GTK_WIDGET(item->data),"package-dialog");
    g_list_free(windows);return result;
}
static bool response_enabled(GtkWidget *dialog,int response) {
    auto *button=gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog),response);
    return button&&gtk_widget_is_sensitive(button);
}
static void capture_dialog(GtkWidget *dialog,const char *name) {
    if(!getenv("MNOS_PACKAGE_TEST_CAPTURE"))return;
    auto *surface=gtk_widget_get_window(dialog);check(surface,"mapped package dialog for capture");
    auto *pixels=gdk_pixbuf_get_from_window(surface,0,0,gdk_window_get_width(surface),gdk_window_get_height(surface));
    check(pixels,"capture actual package dialog pixels");GError *error=nullptr;
    const bool saved=gdk_pixbuf_save(pixels,(test_base+"/"+name).c_str(),"png",&error,nullptr);
    g_object_unref(pixels);const std::string detail=error?error->message:"save package dialog capture";g_clear_error(&error);
    check(saved,detail.c_str());
}
static void drive(const std::function<bool(GtkWidget *)> &step) {
    struct Scenario {std::function<bool(GtkWidget *)> step;std::string error;unsigned calls=0;} scenario{step,{}};
    const auto timer=g_timeout_add(40,[](gpointer data)->gboolean {
        auto &s=*static_cast<Scenario *>(data);auto *dialog=package_dialog();
        try {check(++s.calls<150,"package dialog timed out");if(dialog&&s.step(dialog))return G_SOURCE_REMOVE;}
        catch(const std::exception &error) {s.error=error.what();if(dialog)gtk_dialog_response(GTK_DIALOG(dialog),GTK_RESPONSE_CANCEL);return G_SOURCE_REMOVE;}
        return G_SOURCE_CONTINUE;
    },&scenario);
    install_package(nullptr,nullptr);
    if(g_main_context_find_source_by_id(nullptr,timer))g_source_remove(timer);
    check(scenario.error.empty(),scenario.error.c_str());check(!package_dialog(),"dialog stays open after action");
}
static Window terminal_window(Display *display,Window parent) {
    Window root,up,*children=nullptr;unsigned count=0;Window result=None;
    if(!XQueryTree(display,parent,&root,&up,&children,&count))return None;
    for(unsigned i=0;i<count&&!result;i++) {
        char *name=nullptr;XWindowAttributes attrs{};
        if(XFetchName(display,children[i],&name)&&name&&!strcmp(name,"mnOS packages")&&
           XGetWindowAttributes(display,children[i],&attrs)&&attrs.map_state==IsViewable)result=children[i];
        if(name)XFree(name);
        if(!result)result=terminal_window(display,children[i]);
    }
    if(children)XFree(children);
    return result;
}
static void close_terminal(Display *display,Window terminal) {
    XEvent event{};event.xclient.type=ClientMessage;event.xclient.window=terminal;event.xclient.format=32;
    event.xclient.message_type=XInternAtom(display,"WM_PROTOCOLS",False);
    event.xclient.data.l[0]=XInternAtom(display,"WM_DELETE_WINDOW",False);event.xclient.data.l[1]=CurrentTime;
    XSendEvent(display,terminal,False,NoEventMask,&event);XFlush(display);
    check(until([&]{return terminal_window(display,DefaultRootWindow(display))==None;}),"held package terminal closes");
    check(until([]{return std::string(gtk_label_get_text(GTK_LABEL(status_label))).find("refreshed")!=std::string::npos;}),"package terminal completion refreshes applications");
}
static void verify_terminal(Display *display,const std::string &action,const std::string &target) {
    check(until([]{return fs::exists(test_base+"/bridge.done");}),"converter probe did not run in terminal");
    check(read_file(test_base+"/bridge.argv")==action+"\n"+target+"\n","package action/path must remain literal argv");
    Window terminal=None;
    check(until([&]{terminal=terminal_window(display,DefaultRootWindow(display));return terminal!=None;}),"completed command must remain visible in held xterm");
    check(std::string(gtk_label_get_text(GTK_LABEL(status_label))).find("opened")!=std::string::npos,"terminal status must not claim installation success");
    close_terminal(display,terminal);
    fs::remove(test_base+"/bridge.done");fs::remove(test_base+"/bridge.argv");
}
int main(int argc,char **argv) {
    if(argc==3&&(!strcmp(argv[1],"apt")||!strcmp(argv[1],"inspect")||!strcmp(argv[1],"install"))) {
        const char *directory=getenv("MNOS_PACKAGE_TEST_DIRECTORY");if(!directory)return 2;
        const std::string path=directory;
        std::ofstream(path+"/bridge.argv")<<argv[1]<<'\n'<<argv[2]<<'\n';
        const std::string data=getenv("XDG_DATA_HOME");fs::create_directories(data+"/applications");
        std::ofstream(data+"/applications/mnos-package-probe.desktop")<<"[Desktop Entry]\nType=Application\nName=Installed package probe\nExec=/bin/true\n";
        std::cout<<"Package bridge probe: "<<argv[1]<<' '<<argv[2]<<"\nArchitecture check and APT confirmation would appear here.\n"<<std::flush;
        std::ofstream(path+"/bridge.done")<<"done";
        // A failing converter is held open too: the GUI must not report success
        // merely because xterm started or the user closed its window.
        return !strcmp(argv[1],"inspect")?23:0;
    }
    try {
        check(argc==2,"Usage: gui-packages-test WORK");test_base=argv[1];setenv("MNOS_PACKAGE_TEST_DIRECTORY",test_base.c_str(),1);
        gtk_init(&argc,&argv);g_object_set(gtk_settings_get_default(),"gtk-application-prefer-dark-theme",TRUE,nullptr);
        auto *display=XOpenDisplay(nullptr);check(display,"test X display");
        window=gtk_window_new(GTK_WINDOW_TOPLEVEL);gtk_window_set_title(GTK_WINDOW(window),"mnOS package dialog test");
        status_label=gtk_label_new("");gtk_container_add(GTK_CONTAINER(window),status_label);gtk_widget_show_all(window);
        drive([](GtkWidget *dialog){
            check(!response_enabled(dialog,GTK_RESPONSE_ACCEPT),"empty APT name must disable install");
            check(!response_enabled(dialog,inspect_package_response),"APT cannot inspect local file");
            capture_dialog(dialog,"install-dialog.png");
            gtk_dialog_response(GTK_DIALOG(dialog),GTK_RESPONSE_CANCEL);return true;
        });
        check(!fs::exists(test_base+"/bridge.argv"),"cancel must not launch converter");
        drive([](GtkWidget *dialog){
            auto *entry=named(dialog,"package-name");check(entry,"APT input exists");
            for(const char *bad:{"--yes","bash-","firefox-esr; touch /tmp/mnos-gui-unexpected","/tmp/input.deb","firefox-esr another","$(id)","x"}) {
                gtk_entry_set_text(GTK_ENTRY(entry),bad);check(!response_enabled(dialog,GTK_RESPONSE_ACCEPT),"invalid package name accepted");
            }
            gtk_entry_set_text(GTK_ENTRY(entry),"g++");check(response_enabled(dialog,GTK_RESPONSE_ACCEPT),"plus signs in actual APT package name disabled");
            gtk_entry_set_text(GTK_ENTRY(entry),"firefox-esr");check(response_enabled(dialog,GTK_RESPONSE_ACCEPT),"valid APT name disabled");
            gtk_dialog_response(GTK_DIALOG(dialog),GTK_RESPONSE_ACCEPT);return true;
        });
        verify_terminal(display,"apt","firefox-esr");
        bool discovered=false;for(auto *app:applications)if(!strcmp(g_app_info_get_id(app),"mnos-package-probe.desktop"))discovered=true;
        check(discovered,"terminal close discovers new desktop entry");
        drive([](GtkWidget *dialog){
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(named(dialog,"package-source")),"file");
            auto *file=named(dialog,"package-file");check(GTK_IS_FILE_CHOOSER_BUTTON(file),"local mode needs actual GTK chooser");
            check(gtk_file_chooser_get_local_only(GTK_FILE_CHOOSER(file)),"chooser must use guest local filesystem");
            check(!response_enabled(dialog,GTK_RESPONSE_ACCEPT)&&!response_enabled(dialog,inspect_package_response),"missing local file must disable both actions");
            gtk_dialog_response(GTK_DIALOG(dialog),GTK_RESPONSE_CANCEL);return true;
        });
        const auto package=test_base+"/package with ' quote ; $(unexecuted).deb";std::ofstream(package)<<"test fixture";
        for(const auto action:std::array<int,2>{inspect_package_response,GTK_RESPONSE_ACCEPT}) {
            bool chosen=false;
            drive([&](GtkWidget *dialog){
                auto *file=named(dialog,"package-file");
                if(!chosen) {
                    gtk_combo_box_set_active_id(GTK_COMBO_BOX(named(dialog,"package-source")),"file");
                    check(gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(file),package.c_str()),"select guest package file");chosen=true;return false;
                }
                gchar *selected=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(file));const bool ready=selected&&package==selected;g_free(selected);if(!ready)return false;
                check(response_enabled(dialog,GTK_RESPONSE_ACCEPT)&&response_enabled(dialog,inspect_package_response),"chosen local file enables inspect and install");
                capture_dialog(dialog,"install-dialog-local.png");
                gtk_dialog_response(GTK_DIALOG(dialog),action);return true;
            });
            verify_terminal(display,action==inspect_package_response?"inspect":"install",package);
        }
        // Validate real filesystem cases even if the chooser itself filters them.
        PackageDialog probe{};probe.source=gtk_combo_box_text_new();gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(probe.source),"file","file");
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(probe.source),"file");probe.file=gtk_file_chooser_widget_new(GTK_FILE_CHOOSER_ACTION_OPEN);
        const auto link=test_base+"/symlink.deb";fs::create_symlink(package,link);
        gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(probe.file),link.c_str());
        check(until([&]{gchar *selected=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(probe.file));const bool ready=selected;g_free(selected);return ready;}),"symlink chooser fixture");
        std::string target,error;check(!package_target(probe,target,error),"symlink packages must not be accepted");
        gtk_widget_destroy(probe.file);gtk_widget_destroy(probe.source);
        gtk_widget_destroy(window);for(auto *app:applications)g_object_unref(app);applications.clear();XCloseDisplay(display);
        std::cout<<"PASS Linux package GUI: real APT/local-file dialog, inspect/install, cancellation, validation, literal argv, held xterm output, desktop refresh\n";
        return 0;
    }catch(const std::exception &error){std::cerr<<error.what()<<'\n';return 1;}
}
