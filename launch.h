/* See LICENSE file for copyright and license details. */
enum { LONLINE, LOFFLINE, LDEMO };

/* Resolve, download everything, pick java, extract natives. Blocking, uses progress().
 * Then start a detached supervisor process (own session) that runs the game with output
 * to <instdir>/mctui.log, holds a lock on <instdir>/mctui.pid, runs PreLaunchCommand /
 * WrapperCommand / PostExitCommand, and updates play time in instance.cfg on exit.
 * a may be NULL only for LDEMO. world: quick play singleplayer world dir name or NULL;
 * server: "host[:port]" to join or NULL. fg: do not detach; output on stdout, wait for exit. */
int launch(const Inst *in, const Account *a, int mode, const char *world, const char *server, int fg);
/* Only the preparation: downloads and builds the full java command line. Used by launch() and tests. */
int launchargv(Strv *argv, const Inst *in, const Account *a, int mode, const char *world, const char *server);
pid_t launchpid(const Inst *in); /* pid of the running supervisor (F_GETLK), 0 if not running */
int launchkill(const Inst *in);  /* SIGTERM to the process group of the game */
