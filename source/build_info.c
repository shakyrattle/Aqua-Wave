/* Compiled again whenever anything else is (Makefile), so every build can be told apart (updater.h). */
extern const char app_build_id[];
extern const char app_version[];
#ifndef BUILD_ID
#define BUILD_ID "unknown"
#endif
#ifndef VERSION
#define VERSION "0.0.0"
#endif
const char app_build_id[] = BUILD_ID;
const char app_version[] = VERSION;
