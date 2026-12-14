// SPDX-License-Identifier: GPL-3.0-or-later
// Launched by the broker as a dedicated, unprivileged UID. This process has
// only the encrypted-record's decrypted template, never a password/TOTP seed.
#include "face-capture.hpp"
extern "C" {
#include "face-protocol.h"
}
int main(int argc,char **argv) {
    auto *user=getpwnam("login-camera");if(!user||getuid()!=user->pw_uid||geteuid()!=user->pw_uid||!getuid())return 1;
    rlimit core{0,0};if(setrlimit(RLIMIT_CORE,&core)||prctl(PR_SET_DUMPABLE,0)||prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0))return 1;
    face_camera_request request{};face_camera_response response{};response.magic=FACE_MAGIC;
    if(mlock(&request,sizeof request)||login_read(3,&request,sizeof request)||request.magic!=FACE_MAGIC)return 1;
    try {
        const auto &context=request.context;
        if(context.greeter>1||context.uid<1000||context.operation<LOGIN_ENROLL||context.operation>LOGIN_DISABLE||
           (context.greeter&&context.operation!=LOGIN_VERIFY)||!memchr(context.display,0,sizeof context.display)||
           !getenv("DISPLAY")||strcmp(context.display,getenv("DISPLAY")))return 1;
        auto *target=getpwuid(context.uid);if(!target)return 1;
        std::string label=context.greeter?mnos_text("Sign in via LightDM","通过 LightDM 登录"):
            context.operation==LOGIN_ENROLL?mnos_text("Enroll face","录入人脸"):
            context.operation==LOGIN_DISABLE?mnos_text("Remove face","删除人脸"):mnos_text("Test face verification","测试人脸验证");
        label+="  ·  ";label+=target->pw_name;label+=" (UID "+std::to_string(context.uid)+")  ·  ";label+=context.display;
        response.context=context;
        bool enroll=context.operation==LOGIN_ENROLL;
        if(!gtk_init_check(&argc,&argv))throw std::runtime_error("Display unavailable");
        Sensitive sensitive;memcpy(sensitive.reference.data(),request.reference,512);
        auth_wipe(&request,sizeof request);munlock(&request,sizeof request);
        bool accepted=false;
        {Capture capture(sensitive,enroll);
            {View view(capture,label.c_str());gtk_main();accepted=view.accepted;}
            capture.stop=true;if(capture.worker.joinable())capture.worker.join();
            accepted=accepted&&capture.done&&capture.success;
        }
        response.success=accepted?1:0;
        if(accepted&&enroll)memcpy(response.reference,sensitive.reference.data(),512);
        bool sent=!login_write(3,&response,sizeof response);auth_wipe(&response,sizeof response);
        return accepted&&sent?0:1;
    } catch(...) {auth_wipe(&request,sizeof request);munlock(&request,sizeof request);(void)login_write(3,&response,sizeof response);return 1;}
}
