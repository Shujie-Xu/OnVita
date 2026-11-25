#ifndef ONVITA_DEVLINK_H
#define ONVITA_DEVLINK_H

#ifdef __cplusplus
extern "C" {
#endif

// Development link: lets psv.py on a computer in the same network take a screenshot of this process,
// read its memory numbers and make it crash on purpose. Does nothing unless ux0:data/OnVita/devlink exists.
void devlink_start(int argc, char **argv);

#ifdef __cplusplus
}
#endif

#endif
