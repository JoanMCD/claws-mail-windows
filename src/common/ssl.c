/*
 * Claws Mail -- a GTK based, lightweight, and fast e-mail client
 * Copyright (C) 1999-2026 the Claws Mail team and Hiroyuki Yamamoto
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 * 
 */

#ifdef HAVE_CONFIG_H
#  include "config.h"
#include "claws-features.h"
#endif

#ifdef USE_GNUTLS
#include "defs.h"

#include <stdlib.h>
#include <glib.h>
#include <glib/gi18n.h>
#include <errno.h>
#include <string.h>
#ifdef G_OS_WIN32
#  include <winsock2.h>
#else
#  include <sys/socket.h>
#  include <sys/time.h>
#endif
#include <pthread.h>

#include "claws.h"
#include "utils.h"
#include "ssl.h"
#include "ssl_certificate.h"
#include "hooks.h"

#ifdef HAVE_LIBETPAN
#include <libetpan/mailstream_ssl.h>
#endif

#ifdef USE_PTHREAD
#include <pthread.h>
#endif

#ifdef USE_PTHREAD
typedef struct _thread_data {
	gnutls_session_t ssl;
	gboolean done;
} thread_data;
#endif

#define DEFAULT_GNUTLS_PRIORITY "NORMAL"

static int gnutls_cert_cb(gnutls_session_t session,
		const gnutls_datum_t *req_ca_rdn,
		int nreqs,
		const gnutls_pk_algorithm_t *pk_algos,
		int pk_algos_length,
		gnutls_pcert_st **pcert,
		unsigned int *pcert_length,
		gnutls_privkey_t *privkey)
{
	SSLClientCertHookData hookdata;
	SockInfo *sockinfo = (SockInfo *)gnutls_session_get_ptr(session);
	gnutls_datum_t tmp;
	int r;

	hookdata.account = sockinfo->account;
	hookdata.cert_path = NULL;
	hookdata.password = NULL;
	hookdata.is_smtp = sockinfo->is_smtp;
	hooks_invoke(SSLCERT_GET_CLIENT_CERT_HOOKLIST, &hookdata);

	if (hookdata.cert_path == NULL) {
		g_free(hookdata.password);
		return 0;
	}

	if ((r = gnutls_load_file(hookdata.cert_path, &tmp)) != 0) {
		debug_print("couldn't load file '%s': %d\n",
				hookdata.cert_path, r);
		g_free(hookdata.password);
		return 0;
	}
	debug_print("trying to load client cert+key from file '%s'\n",
			hookdata.cert_path);

	if ((r = gnutls_pcert_import_x509_raw(&sockinfo->client_crt, &tmp,
				GNUTLS_X509_FMT_PEM, 0)) != 0) {
		debug_print("couldn't import x509 cert from PEM file '%s': %d\n",
				hookdata.cert_path, r);
		g_free(hookdata.password);
		return 0;
	}
	debug_print("loaded client certificate...\n");

	gnutls_privkey_init(&sockinfo->client_key);
	if ((r = gnutls_privkey_import_x509_raw(sockinfo->client_key, &tmp,
				GNUTLS_X509_FMT_PEM, hookdata.password, 0)) != 0) {
		debug_print("couldn't import x509 pkey from PEM file '%s': %d\n",
				hookdata.cert_path, r);
		g_free(hookdata.password);
		gnutls_privkey_deinit(sockinfo->client_key);
		return 0;
	}
	debug_print("loaded client private key...\n");

	gnutls_free(tmp.data);

	*pcert_length = 1;
	*pcert = &sockinfo->client_crt;
	*privkey = sockinfo->client_key;

	return 0;
}

const gchar *claws_ssl_get_cert_file(void)
{
#ifndef G_OS_WIN32
	const char *cert_files[]={
		"/etc/ssl/cert.pem",
		"/etc/pki/tls/certs/ca-bundle.crt",
		"/etc/certs/ca-bundle.crt",
		"/etc/ssl/ca-bundle.pem",
		"/usr/share/ssl/certs/ca-bundle.crt",
		"/etc/ssl/certs/ca-certificates.crt",
		"/usr/local/ssl/certs/ca-bundle.crt",
		"/etc/apache/ssl.crt/ca-bundle.crt",
		"/usr/share/curl/curl-ca-bundle.crt",
		"/usr/share/curl/curl-ca-bundle.crt",
		"/usr/lib/ssl/cert.pem",
		NULL};
	int i;
#endif

	/* We honor this environment variable on all platforms. */
	if (g_getenv("SSL_CERT_FILE"))
		return g_getenv("SSL_CERT_FILE");

#ifndef G_OS_WIN32
	for (i = 0; cert_files[i]; i++) {
		if (is_file_exist(cert_files[i]))
			return cert_files[i];
	}
	return NULL;
#else
	return w32_get_cert_file();
#endif
}

const gchar *claws_ssl_get_cert_dir(void)
{
	if (g_getenv("SSL_CERT_DIR"))
		return g_getenv("SSL_CERT_DIR");
#ifndef G_OS_WIN32
	const char *cert_dirs[]={
		"/etc/pki/tls/certs",
		"/etc/certs",
		"/usr/share/ssl/certs",
		"/etc/ssl/certs",
		"/usr/local/ssl/certs",
		"/etc/apache/ssl.crt",
		"/usr/share/curl",
		"/usr/lib/ssl/certs",
		NULL};
	int i;
    	
	for (i = 0; cert_dirs[i]; i++) {
		if (is_dir_exist(cert_dirs[i]))
			return cert_dirs[i];
	}
	return NULL;
#else
	return NULL;
#endif
}

void ssl_init(void)
{
#ifdef HAVE_LIBETPAN
	mailstream_gnutls_init_not_required();
#endif	
	gnutls_global_init();
}

void ssl_done(void)
{
	gnutls_global_deinit();
}

/* TLS handshake
 *
 * gnutls_handshake() runs blocking in a worker thread.  The socket gets
 * SO_RCVTIMEO/SO_SNDTIMEO and the retry loop a deadline, so a stalled
 * server (e.g. one that accepts TCP but never answers the ClientHello)
 * makes the handshake fail after io_timeout instead of hanging; the thread
 * therefore always terminates and is joined -- no pthread_cancel(), which
 * could leave gnutls/winpthreads state corrupted.
 */
typedef struct _SSLHandshake {
	gnutls_session_t session;
	gnutls_certificate_credentials_t xcred;
	SockInfo *sockinfo;
	guint timeout_secs;
	gint result;
	gint done;		/* atomic */
	gint cancelled;		/* atomic */
	GThread *thread;
} SSLHandshake;

static void ssl_set_socket_timeouts(SockInfo *sockinfo, guint secs)
{
#ifdef G_OS_WIN32
	DWORD ms = secs * 1000;
	setsockopt(sockinfo->sock, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof(ms));
	setsockopt(sockinfo->sock, SOL_SOCKET, SO_SNDTIMEO, (const char *)&ms, sizeof(ms));
#else
	struct timeval tv;
	tv.tv_sec = secs;
	tv.tv_usec = 0;
	setsockopt(sockinfo->sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(sockinfo->sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
}

static gint ssl_handshake_run(SSLHandshake *hs)
{
	gint64 deadline = g_get_monotonic_time() +
		(gint64)hs->timeout_secs * G_USEC_PER_SEC;
	gint result;

	do {
		if (g_atomic_int_get(&hs->cancelled))
			return GNUTLS_E_INTERRUPTED;
		result = gnutls_handshake(hs->session);
		if (result >= 0)
			break;
		if (g_get_monotonic_time() > deadline) {
			result = GNUTLS_E_TIMEDOUT;
			break;
		}
		if (result == GNUTLS_E_AGAIN) {
			/* non-blocking socket (STARTTLS with an active watch on
			 * Windows): wait for readiness instead of spinning; the
			 * short timeout also lets cancellation take effect */
			fd_set fds;
			struct timeval tv;

			tv.tv_sec = 0;
			tv.tv_usec = 250000;
			FD_ZERO(&fds);
			FD_SET(hs->sockinfo->sock, &fds);
			if (gnutls_record_get_direction(hs->session))
				select(hs->sockinfo->sock + 1, NULL, &fds, NULL, &tv);
			else
				select(hs->sockinfo->sock + 1, &fds, NULL, NULL, &tv);
		}
	} while (result == GNUTLS_E_AGAIN || result == GNUTLS_E_INTERRUPTED);

	return result;
}

static gpointer ssl_handshake_thread(gpointer data)
{
	SSLHandshake *hs = (SSLHandshake *)data;

	hs->result = ssl_handshake_run(hs);
	g_atomic_int_set(&hs->done, 1);
	return NULL;
}

static guint ssl_handshake_timeout(void)
{
	guint t = sock_get_io_timeout();
	return t > 0 ? t : 60;
}

gnutls_x509_crt_t *ssl_get_certificate_chain(gnutls_session_t session, unsigned int *list_len)
{
	const gnutls_datum_t *raw_cert_list;
	gnutls_x509_crt_t *certs = NULL;
	gboolean result = TRUE;

	*list_len = 0;
	if (!session)
		return NULL;

	raw_cert_list = gnutls_certificate_get_peers(session, list_len);

	if (raw_cert_list && *list_len && gnutls_certificate_type_get(session) == GNUTLS_CRT_X509) {
		unsigned int i;

		if (*list_len > 128)
			*list_len = 128;

		certs = g_malloc0(sizeof(gnutls_x509_crt_t) * (*list_len));

		for(i = 0 ; i < *list_len ; i++) {
			int r;

			r = gnutls_x509_crt_init(&certs[i]);
			if (r == 0)
				r = gnutls_x509_crt_import(certs[i], &raw_cert_list[i], GNUTLS_X509_FMT_DER);
			if (r < 0) {
				g_warning("cert get failure: %d %s", r, gnutls_strerror(r));

				result = FALSE;
				break;
			}
		}
		if (!result) {
			do {
				gnutls_x509_crt_deinit(certs[i]);
			} while (i--);

			g_free(certs);
			*list_len = 0;

			return NULL;
		}
	}

	return certs;
}

/* Prepares a gnutls session on an already connected socket. */
static gboolean ssl_socket_setup(SockInfo *sockinfo, gnutls_session_t *out_session,
				 gnutls_certificate_credentials_t *out_xcred)
{
	gnutls_session_t session = NULL;
	gnutls_certificate_credentials_t xcred;
	int r;

	if (gnutls_certificate_allocate_credentials (&xcred) != 0)
		return FALSE;

	r = gnutls_init(&session, GNUTLS_CLIENT);
	if (session == NULL || r != 0) {
		gnutls_certificate_free_credentials(xcred);
		return FALSE;
	}

	if (sockinfo->gnutls_priority && strlen(sockinfo->gnutls_priority)) {
		r = gnutls_priority_set_direct(session, sockinfo->gnutls_priority, NULL);
		debug_print("Setting GnuTLS priority to %s, status = %d\n",
			    sockinfo->gnutls_priority, r);
	}
	else {
		gnutls_priority_set_direct(session, DEFAULT_GNUTLS_PRIORITY, NULL);
	}

	gnutls_record_disable_padding(session);

	/* If we have a host name, rather than a numerical IP address, tell
	 * gnutls to send it in the server name identification extension field,
	 * to give the server a chance to select the correct certificate in the
	 * virtual hosting case where multiple domain names are hosted on the
	 * same IP address. */
	if (sockinfo->use_tls_sni &&
			sockinfo->hostname != NULL &&
			!is_numeric_host_address(sockinfo->hostname)) {
		r = gnutls_server_name_set(session, GNUTLS_NAME_DNS,
				sockinfo->hostname, strlen(sockinfo->hostname));
		debug_print("Set GnuTLS session server name indication to %s, status = %d\n",
			    sockinfo->hostname, r);
	}

	gnutls_credentials_set(session, GNUTLS_CRD_CERTIFICATE, xcred);

	if (claws_ssl_get_cert_file()) {
		r = gnutls_certificate_set_x509_trust_file(xcred, claws_ssl_get_cert_file(),  GNUTLS_X509_FMT_PEM);
		if (r < 0)
			g_warning("can't read SSL_CERT_FILE '%s': %s",
				claws_ssl_get_cert_file(),
				gnutls_strerror(r));
	} else {
		debug_print("Can't find SSL ca-certificates file\n");
	}
	gnutls_certificate_set_verify_flags (xcred, GNUTLS_VERIFY_ALLOW_X509_V1_CA_CRT);

	gnutls_transport_set_ptr(session, (gnutls_transport_ptr_t) GINT_TO_POINTER(sockinfo->sock));

	gnutls_session_set_ptr(session, sockinfo);
	debug_print("setting certificate callback function\n");
	gnutls_certificate_set_retrieve_function2(xcred, gnutls_cert_cb);

	*out_session = session;
	*out_xcred = xcred;
	return TRUE;
}

/* After a successful handshake: verify the server certificate chain (may
 * show a dialog, so main thread only) and attach the session to the socket.
 * Frees session and credentials on failure. */
static gboolean ssl_socket_finish(SockInfo *sockinfo, gnutls_session_t session,
				  gnutls_certificate_credentials_t xcred)
{
	unsigned int i, cert_list_length;
	gnutls_x509_crt_t *certs = NULL;

	/* Get server's certificate (note: beware of dynamic allocation) */
	certs = ssl_get_certificate_chain(session, &cert_list_length);

	if (!certs) {
		gnutls_certificate_free_credentials(xcred);
		gnutls_deinit(session);
		return FALSE;
	}

	if (!ssl_certificate_check_chain(certs, cert_list_length, sockinfo->hostname, sockinfo->port,
					 sockinfo->ssl_cert_auto_accept)) {
		for (i = 0; i < cert_list_length; i++)
			gnutls_x509_crt_deinit(certs[i]);
		g_free(certs);
		gnutls_certificate_free_credentials(xcred);
		gnutls_deinit(session);
		return FALSE;
	}

	for (i = 0; i < cert_list_length; i++)
		gnutls_x509_crt_deinit(certs[i]);
	g_free(certs);

	sockinfo->ssl = session;
	sockinfo->xcred = xcred;
	return TRUE;
}

/* Synchronous variant (STARTTLS, OAuth2): the handshake runs in a thread
 * while the GUI keeps being serviced. */
gboolean ssl_init_socket(SockInfo *sockinfo)
{
	SSLHandshake hs;
	int r;

	memset(&hs, 0, sizeof(hs));
	if (!ssl_socket_setup(sockinfo, &hs.session, &hs.xcred))
		return FALSE;

	hs.sockinfo = sockinfo;
	hs.timeout_secs = ssl_handshake_timeout();
	ssl_set_socket_timeouts(sockinfo, hs.timeout_secs);

	hs.thread = g_thread_try_new("ssl-handshake", ssl_handshake_thread, &hs, NULL);
	if (hs.thread == NULL) {
		hs.result = ssl_handshake_run(&hs);
	} else {
		debug_print("waiting for TLS handshake thread...\n");
		while (!g_atomic_int_get(&hs.done))
			claws_do_idle();	/* keep the GUI alive */
		g_thread_join(hs.thread);
	}
	ssl_set_socket_timeouts(sockinfo, 0);
	r = hs.result;
	debug_print("TLS handshake returned %d\n", r);

	if (r < 0) {
		g_warning("TLS connection failed (%s)", gnutls_strerror(r));
		gnutls_certificate_free_credentials(hs.xcred);
		gnutls_deinit(hs.session);
		return FALSE;
	}

	return ssl_socket_finish(sockinfo, hs.session, hs.xcred);
}

/* Asynchronous variant: returns at once, calls func(sockinfo, success, data)
 * from the main loop when done.  After ssl_init_socket_async_cancel() the
 * handshake object owns (and eventually closes) sockinfo, and func is not
 * called. */
struct _SSLAsyncHandshake {
	SSLHandshake hs;
	SSLInitDoneFunc func;
	gpointer data;
	gboolean finishing;
	guint idle_id;
};

static void ssl_async_free(SSLAsyncHandshake *ah, gboolean close_sock)
{
	if (ah->hs.session) {
		gnutls_certificate_free_credentials(ah->hs.xcred);
		gnutls_deinit(ah->hs.session);
	}
	if (close_sock)
		sock_close(ah->hs.sockinfo, TRUE);
	g_free(ah);
}

static gboolean ssl_async_poll(gpointer data)
{
	SSLAsyncHandshake *ah = (SSLAsyncHandshake *)data;
	SockInfo *sockinfo = ah->hs.sockinfo;
	gnutls_session_t session;
	gnutls_certificate_credentials_t xcred;
	gboolean ok;

	if (!g_atomic_int_get(&ah->hs.done))
		return G_SOURCE_CONTINUE;

	ah->idle_id = 0;
	g_thread_join(ah->hs.thread);
	ah->hs.thread = NULL;

	if (g_atomic_int_get(&ah->hs.cancelled)) {
		debug_print("TLS handshake cancelled\n");
		ssl_async_free(ah, TRUE);
		return G_SOURCE_REMOVE;
	}

	ssl_set_socket_timeouts(sockinfo, 0);
	debug_print("TLS handshake returned %d\n", ah->hs.result);

	if (ah->hs.result < 0) {
		SSLInitDoneFunc func = ah->func;
		gpointer fdata = ah->data;

		g_warning("TLS connection failed (%s)", gnutls_strerror(ah->hs.result));
		ssl_async_free(ah, FALSE);	/* frees session, keeps socket */
		func(sockinfo, FALSE, fdata);
		return G_SOURCE_REMOVE;
	}

	/* hand session over to ssl_socket_finish, which frees it on failure */
	session = ah->hs.session;
	xcred = ah->hs.xcred;
	ah->hs.session = NULL;
	ah->finishing = TRUE;
	ok = ssl_socket_finish(sockinfo, session, xcred);	/* may run a dialog */
	ah->finishing = FALSE;

	if (g_atomic_int_get(&ah->hs.cancelled)) {
		/* cancelled while the certificate dialog was up */
		ssl_async_free(ah, TRUE);	/* sock_close frees sockinfo->ssl */
		return G_SOURCE_REMOVE;
	}

	{
		SSLInitDoneFunc func = ah->func;
		gpointer fdata = ah->data;
		g_free(ah);
		func(sockinfo, ok, fdata);
	}
	return G_SOURCE_REMOVE;
}

SSLAsyncHandshake *ssl_init_socket_async(SockInfo *sockinfo,
					 SSLInitDoneFunc func, gpointer data)
{
	SSLAsyncHandshake *ah = g_new0(SSLAsyncHandshake, 1);

	ah->func = func;
	ah->data = data;
	ah->hs.sockinfo = sockinfo;
	ah->hs.timeout_secs = ssl_handshake_timeout();

	if (!ssl_socket_setup(sockinfo, &ah->hs.session, &ah->hs.xcred)) {
		g_free(ah);
		return NULL;
	}
	ssl_set_socket_timeouts(sockinfo, ah->hs.timeout_secs);

	ah->hs.thread = g_thread_try_new("ssl-handshake", ssl_handshake_thread,
					 &ah->hs, NULL);
	if (ah->hs.thread == NULL) {
		ssl_set_socket_timeouts(sockinfo, 0);
		ssl_async_free(ah, FALSE);
		return NULL;
	}
	/* 50 ms polling of an atomic flag; cheap and avoids cross-thread
	 * main-context wakeups racing with cancellation */
	ah->idle_id = g_timeout_add(50, ssl_async_poll, ah);
	return ah;
}

void ssl_init_socket_async_cancel(SSLAsyncHandshake *ah)
{
	if (ah == NULL)
		return;
	g_atomic_int_set(&ah->hs.cancelled, 1);
	if (!ah->finishing) {
		/* unblock recv()/send() in the worker */
#ifdef G_OS_WIN32
		shutdown(ah->hs.sockinfo->sock, SD_BOTH);
#else
		shutdown(ah->hs.sockinfo->sock, SHUT_RDWR);
#endif
	}
}

void ssl_done_socket(SockInfo *sockinfo)
{
	if (sockinfo && sockinfo->ssl) {
		if (sockinfo->xcred)
			gnutls_certificate_free_credentials(sockinfo->xcred);
		gnutls_deinit(sockinfo->ssl);
		gnutls_pcert_deinit(&sockinfo->client_crt);
		gnutls_privkey_deinit(sockinfo->client_key);
		sockinfo->client_key = NULL;
		sockinfo->xcred = NULL;
		sockinfo->ssl = NULL;
	}
}

#endif /* USE_GNUTLS */
