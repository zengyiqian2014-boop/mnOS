/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_FACE_ROUTE_H
#define MNOS_FACE_ROUTE_H
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* A PAM service name alone is not proof of which program opened the handle.
 * Compare the running image to the root-owned LightDM executable. */
static inline int face_lightdm_process(pid_t pid) {
    char proc[64];
    struct stat program, running;
    if (pid <= 1) return 0;
    snprintf(proc,sizeof proc,"/proc/%ld/exe",(long)pid);
    return !stat("/usr/sbin/lightdm",&program) && S_ISREG(program.st_mode) &&
        program.st_uid==0 && !(program.st_mode&022) && !stat(proc,&running) &&
        program.st_dev==running.st_dev && program.st_ino==running.st_ino;
}

/* Accept a local numeric display with an optional screen zero. Always pass
 * the canonical display to the X11 worker and to the authority lookup. */
static inline int face_display_name(const char *value,char result[32]) {
    if (!value || value[0]!=':' || value[1]<'0' || value[1]>'9') return 0;
    size_t n=1;
    while (value[n]>='0' && value[n]<='9') if (++n>6) return 0;
    if ((n>2 && value[1]=='0') || (value[n] && strcmp(value+n,".0"))) return 0;
    memcpy(result,value,n);
    result[n]=0;
    return 1;
}
#endif
