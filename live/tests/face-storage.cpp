// SPDX-License-Identifier: GPL-3.0-or-later
// Real cryptography/model execution; no photographs of actual people.
#include "face-capture.hpp"
#include "face-record.hpp"
#include <cassert>
#include <grp.h>

// Drive the real GTK buttons with a completed fixture. The camera thread has
// already stopped and the no-device result was independently checked below.
static void exercise_consent(Capture &capture,bool match,bool confirm) {
    assert(!capture.worker.joinable()&&capture.done);
    capture.success=match;
    View dialog(capture,"LightDM  demo  (UID 1000)  :99");
    assert(!dialog.accepted&&!gtk_widget_is_sensitive(dialog.approve));
    gtk_button_clicked(GTK_BUTTON(dialog.approve));
    assert(!dialog.accepted);
    struct Choice {View &view;bool match,confirm;} choice{dialog,match,confirm};
    g_timeout_add(250,[](gpointer arg)->gboolean {
        auto &c=*static_cast<Choice *>(arg);
        assert(!c.view.accepted);
        assert(bool(gtk_widget_is_sensitive(c.view.approve))==c.match);
        if(!c.match) {
            gtk_button_clicked(GTK_BUTTON(c.view.approve));
            assert(!c.view.accepted);
        }
        gtk_button_clicked(GTK_BUTTON(c.confirm?c.view.approve:c.view.close));
        return G_SOURCE_REMOVE;
    },&choice);
    gtk_main();
    assert(dialog.accepted==(match&&confirm));
}
int main(){
    assert(getenv("MNOS_AUTH_TEST_CONTAINER"));assert(!setgroups(0,nullptr)&&!setgid(1000)&&!setuid(1000));
    Sensitive sensitive;face_auth::Record record;record.uid=1000;
    assert(random_bytes(record.salt.data(),16)&&random_bytes(sensitive.key.data(),32));
    sensitive.reference.fill(float(1/std::sqrt(128.)));
    assert(face_auth::seal(record,sensitive.key.data(),sensitive.reference.data()));
    assert(!memmem(&record,sizeof record,sensitive.reference.data(),512));
    std::array<float,128> plain{};assert(face_auth::open(record,sensitive.key.data(),plain.data())&&plain==sensitive.reference);
    record.uid++;assert(!face_auth::open(record,sensitive.key.data(),plain.data()));record.uid--;
    record.encrypted[0]^=1;assert(!face_auth::open(record,sensitive.key.data(),plain.data()));record.encrypted[0]^=1;
    sensitive.key[0]^=1;assert(!face_auth::open(record,sensitive.key.data(),plain.data()));
    const char *code="0123456789abcdef0123456789abcdef";factor_recovery_hash(code,record.salt.data(),record.recovery[0].data());
    assert(face_auth::recovery(record,code)&&!face_auth::recovery(record,code));auth_wipe(plain.data(),sizeof plain);
    // Regression for the camera-axis inversion that reported frontal faces as
    // 180 degrees. Project known head poses, then run the actual pose estimator.
    const std::vector<cv::Point3d> model{{-32,-34,26},{32,-34,26},{0,0,0},{-23,25,20},{23,25,20}};
    cv::Mat intrinsics=(cv::Mat_<double>(3,3)<<640,0,320,0,640,240,0,0,1);
    for(double angle:{-25.,0.,25.}){
        cv::Mat rotation=(cv::Mat_<double>(3,1)<<0,angle*CV_PI/180,0),translation=(cv::Mat_<double>(3,1)<<0,0,600);
        std::vector<cv::Point2d> landmarks;cv::projectPoints(model,rotation,translation,intrinsics,cv::noArray(),landmarks);
        double measured=999;assert(estimate_yaw(landmarks,640,480,measured)&&std::abs(measured-angle)<.1);
    }
    auto detector=cv::FaceDetectorYN::create("/usr/share/mnos/face/yunet.onnx","",cv::Size(320,240),0.9f);
    cv::Mat black=cv::Mat::zeros(240,320,CV_8UC3),faces;detector->detect(black,faces);assert(faces.rows==0);
    auto recognizer=cv::FaceRecognizerSF::create("/usr/share/mnos/face/sface.onnx","");assert(recognizer);
    assert(camera_inventory().devices.empty());
    Capture capture(sensitive,true);capture.worker.join();assert(capture.done&&!capture.success);
    assert(!setenv("HOME","/home/demo",1)&&gtk_init_check(nullptr,nullptr));
    exercise_consent(capture,false,false);
    exercise_consent(capture,true,false);
    exercise_consent(capture,true,true);
    puts("PASS GTK camera consent: match alone waits, cancel denies, approval requires match");
    puts("PASS face encryption, UID binding, tamper/wrong-key rejection, one-use recovery, pinned model inference, blank-image rejection, no-camera rejection. No physical-camera validation.");
}
