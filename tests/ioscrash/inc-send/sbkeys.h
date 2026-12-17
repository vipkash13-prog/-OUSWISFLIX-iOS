/* tests/ioscrash/send.sh: a build that sends (crashrep_available), to a placeholder: the harness's network calls write
   each request (its path, headers and body) to files instead. The real relay's address never goes in any file here */
#define SB_CRASH_URL "https://relay.placeholder.invalid/r"
