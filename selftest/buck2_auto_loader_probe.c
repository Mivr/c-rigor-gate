#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

unsigned int la_version(unsigned int version)
{
    return version;
}

static void read_effective_capabilities(char *effective, size_t capacity)
{
    char line[256];
    FILE *status = fopen("/proc/self/status", "r");
    while (status != NULL && fgets(line, sizeof line, status) != NULL) {
        if (strncmp(line, "CapEff:\t", 8) == 0) {
            snprintf(effective, capacity, "%.16s", line + 8);
        }
    }
    if (status != NULL) {
        fclose(status);
    }
}

__attribute__((constructor)) static void record_load(void)
{
    const char *drop = getenv("BUCK2_AUTO_PROBE_DROP");
    char path[1024];
    char effective[32] = "unknown";
    if (drop == NULL) {
        return;
    }
    read_effective_capabilities(effective, sizeof effective);
    snprintf(path, sizeof path, "%s/loads", drop);
    FILE *record = fopen(path, "a");
    if (record != NULL) {
        fprintf(record, "uid %d capeff %s\n", (int)getuid(), effective);
        fclose(record);
    }
}
