#include "output.h"
#include <stdio.h>

void uecp_output_open(UecpOutput *out) {
    const char *endpoint = g_getenv("LINRAD_UECP_OUT");
    if (!endpoint) return;
    GError *error = NULL;
    char **parts = g_strsplit(endpoint, ":", 2);
    guint64 port = 0;
    GInetAddress *ip = g_inet_address_new_from_string(parts[0]);
    gboolean valid = ip && g_inet_address_get_family(ip) == G_SOCKET_FAMILY_IPV4 &&
        parts[1] && g_ascii_string_to_unsigned(parts[1], 10, 1, 65535, &port, NULL);
    g_strfreev(parts);
    if (!valid) {
        fprintf(stderr, "Invalid UECP destination %s\n", endpoint);
        g_clear_object(&ip);
        return;
    }
    GSocketAddress *address = g_inet_socket_address_new(ip, port);
    g_object_unref(ip);
    out->socket = g_socket_new(G_SOCKET_FAMILY_IPV4, G_SOCKET_TYPE_DATAGRAM,
                               G_SOCKET_PROTOCOL_UDP, &error);
    if (out->socket && !g_socket_connect(out->socket, address, NULL, &error))
        g_clear_object(&out->socket);
    g_object_unref(address);
    if (error) {
        fprintf(stderr, "UECP output %s: %s\n", endpoint, error->message);
        g_error_free(error);
    } else {
        g_socket_set_blocking(out->socket, FALSE);
        fprintf(stderr, "UECP 5.1 UDP output to %s\n", endpoint);
    }
}

gboolean uecp_output_send(UecpOutput *out, const uint8_t *wire, size_t size) {
    GError *error = NULL;
    if (g_socket_send(out->socket, (const char *)wire, size, NULL, &error) == (gssize)size) {
        out->warned = FALSE;
        return TRUE;
    }
    if (!out->warned) fprintf(stderr, "UECP send failed: %s\n", error ? error->message : "short datagram");
    out->warned = TRUE;
    g_clear_error(&error);
    return FALSE;
}
