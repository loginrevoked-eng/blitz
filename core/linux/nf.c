#include "nf.h"

#include <nftables/libnftables.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t active_port;
static int filter_installed;
static int cleanup_registered;

/* Create a context whose stdout/stderr output is captured in buffers
 * instead of being printed to the console. */
static struct nft_ctx *nft_ctx_new_quiet(void)
{
    struct nft_ctx *nft = nft_ctx_new(NFT_CTX_DEFAULT);
    if (!nft)
    {
        return NULL;
    }

    if (nft_ctx_buffer_output(nft) != 0 || nft_ctx_buffer_error(nft) != 0)
    {
        nft_ctx_free(nft);
        return NULL;
    }
    return nft;
}

static int nft_run_command(const char *cmd)
{
    struct nft_ctx *nft = nft_ctx_new_quiet();
    if (!nft)
    {
        return -1;
    }

    int ret = nft_run_cmd_from_buffer(nft, cmd);
    nft_ctx_free(nft);
    return ret == 0 ? 0 : -1;
}

static int nft_object_exists(const char *cmd)
{
    struct nft_ctx *nft = nft_ctx_new_quiet();
    if (!nft)
    {
        return 0;
    }

    int exists = nft_run_cmd_from_buffer(nft, cmd) == 0;
    nft_ctx_free(nft);
    return exists;
}

static void nft_cleanup_at_exit(void)
{
    if (filter_installed)
    {
        nft_undrop_tcp(active_port);
    }
}

int nft_drop_tcp(uint16_t port)
{
    if (filter_installed)
    {
        return active_port == port ? 0 : -1;
    }

    if (!cleanup_registered)
    {
        if (atexit(nft_cleanup_at_exit) != 0)
        {
            return -1;
        }
        cleanup_registered = 1;
    }

    if (!nft_object_exists("list table inet filter") &&
        nft_run_command("add table inet filter") != 0)
    {
        return -1;
    }

    if (!nft_object_exists("list chain inet filter input") &&
        nft_run_command("add chain inet filter input { type filter hook input priority 0; }") != 0)
    {
        return -1;
    }

    char add_cmd[256];
    snprintf(add_cmd, sizeof(add_cmd),
             "add rule inet filter input tcp dport %u drop comment \"drop_%u\"",
             port, port);
    if (nft_run_command(add_cmd) != 0)
    {
        return -1;
    }

    active_port = port;
    filter_installed = 1;
    return 0;
}

int nft_undrop_tcp(uint16_t port)
{
    if (!filter_installed || active_port != port)
    {
        return -1;
    }

    struct nft_ctx *nft = nft_ctx_new_quiet();
    if (!nft)
    {
        return -1;
    }

    nft_ctx_output_set_flags(nft, NFT_CTX_OUTPUT_HANDLE);
    if (nft_run_cmd_from_buffer(nft, "list chain inet filter input") != 0)
    {
        nft_ctx_free(nft);
        return -1;
    }

    const char *out = nft_ctx_get_output_buffer(nft);
    char target[32];
    snprintf(target, sizeof(target), "\"drop_%u\"", port);

    const char *match = out ? strstr(out, target) : NULL;
    const char *handle_str = match ? strstr(match, "# handle ") : NULL;
    if (!handle_str)
    {
        nft_ctx_free(nft);
        return -1;
    }

    char *end = NULL;
    unsigned long handle = strtoul(handle_str + 9, &end, 10);
    if (end == handle_str + 9 || handle == 0)
    {
        nft_ctx_free(nft);
        return -1;
    }

    char del_cmd[128];
    snprintf(del_cmd, sizeof(del_cmd),
             "delete rule inet filter input handle %lu", handle);

    int ret = nft_run_cmd_from_buffer(nft, del_cmd);
    nft_ctx_free(nft);
    if (ret != 0)
    {
        return -1;
    }

    filter_installed = 0;
    active_port = 0;
    return 0;
}
