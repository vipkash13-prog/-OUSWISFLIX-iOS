/* tests/lanfile: the phone's file server for casting a download (src/phone/lanfile.c), driven from run.sh over stdin:
   start<TAB>ip<TAB>film[<TAB>sub], check, drop (its listening socket gone, as iOS takes one back), stop, quit */
#include "phone/lanfile.c"
int main(void) { char line[2048]; setvbuf(stdout, NULL, _IOLBF, 0);
  while (fgets(line, sizeof line, stdin)) { char cmd[16] = "", a1[256] = "", a2[1024] = "", a3[1024] = ""; line[strcspn(line, "\n")] = 0; /* (fields apart by tabs: names with spaces) */
    char *f[4] = { cmd, a1, a2, a3 }; size_t fc[4] = { sizeof cmd, sizeof a1, sizeof a2, sizeof a3 }; char *p = line; for (int i = 0; i < 4 && p; i++) { char *t = strchr(p, '\t'); if (t) *t = 0; snprintf(f[i], fc[i], "%s", p); p = t ? t + 1 : NULL; }
    if (!strcmp(cmd, "lanip")) { char ip[48] = ""; int ok = lanfile_lan_ip(a1[0] ? a1 : NULL, ip, sizeof ip); printf("LANIP %d %s\n", ok, ip); }
    else if (!strcmp(cmd, "start")) { char u[1400] = ""; int ok = lanfile_start(a1, a2, u, sizeof u); printf("URL0 %d %s\n", ok, u); if (ok && a3[0]) { char s[1400] = ""; ok = lanfile_add(a3, s, sizeof s); printf("URL1 %d %s\n", ok, s); } }
    else if (!strcmp(cmd, "check")) printf("CHECK %d\n", lanfile_check(NULL));
    else if (!strcmp(cmd, "drop")) { lf_down(); printf("DROPPED\n"); }
    else if (!strcmp(cmd, "url")) { char u[1400] = ""; int ok = lanfile_url(0, u, sizeof u); printf("URL0 %d %s\n", ok, u); }
    else if (!strcmp(cmd, "stats")) printf("STATS on=%d hits=%ld idle=%.1f\n", lanfile_on(), lanfile_hits(), lanfile_idle());
    else if (!strcmp(cmd, "stop")) { lanfile_stop(); printf("STOPPED\n"); }
    else if (!strcmp(cmd, "quit")) break; }
  lanfile_stop(); return 0; }
