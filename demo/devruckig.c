/*
 * devruckig.c - QNX resource manager for /dev/ruckig (see devruckig.h).
 * QNX APIs: dispatch_create, iofunc_attr_init, iofunc_func_init, resmgr_attach,
 * dispatch_block/dispatch_handler, iofunc_read_verify/iofunc_write_verify,
 * resmgr_msgget, MsgReply.
 * Copyright (c) 2026 Carter Cole. MIT License.
 */
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "devruckig.h"

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t io_funcs;
static iofunc_attr_t attr;
static devruckig_format_fn g_fmt;
static devruckig_command_fn g_cmd;
static void *g_user;
static dispatch_t *g_dpp;

/* One consistent snapshot per open(): the first read() formats it, later reads
 * at a non-zero offset return EOF. `cat /dev/ruckig` reads 4 KB+ at once. */
static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    char buf[4096];
    size_t n = 0;
    if (ocb->offset == 0) {
        int len = g_fmt(buf, sizeof buf, g_user);
        n = len > 0 ? (size_t)len : 0;
        if (n > msg->i.nbytes)
            n = msg->i.nbytes;
        ocb->offset += (off_t)n;
        ocb->attr->flags |= IOFUNC_ATTR_ATIME;
    }
    MsgReply(ctp->rcvid, (long)n, buf, n);
    return _RESMGR_NOREPLY;
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_write_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    size_t nbytes = _IO_WRITE_GET_NBYTES(msg);
    char buf[512];
    if (nbytes >= sizeof buf)
        return E2BIG;
    if (resmgr_msgget(ctp, buf, nbytes, sizeof msg->i) == -1)
        return errno;
    buf[nbytes] = '\0';
    st = g_cmd(buf, g_user);
    if (st != EOK)
        return st;
    _IO_SET_WRITE_NBYTES(ctp, nbytes);
    ocb->attr->flags |= IOFUNC_ATTR_MTIME | IOFUNC_ATTR_CTIME;
    return _RESMGR_NPARTS(0);
}

static void *dispatch_thread(void *arg)
{
    dispatch_context_t *ctp = arg;
    pthread_setname_np(pthread_self(), "devruckig");
    for (;;) {
        dispatch_context_t *c = dispatch_block(ctp);
        if (c == NULL)
            break;
        ctp = c;
        dispatch_handler(ctp);
    }
    return NULL;
}

int devruckig_start(const char *path, devruckig_format_fn fmt, devruckig_command_fn cmd, void *user)
{
    g_fmt = fmt;
    g_cmd = cmd;
    g_user = user;
    if ((g_dpp = dispatch_create()) == NULL)
        return -1;
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = io_read;
    io_funcs.write = io_write;
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);
    if (resmgr_attach(g_dpp, &rattr, path, _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr) == -1)
        return -1;
    dispatch_context_t *ctp = dispatch_context_alloc(g_dpp);
    if (ctp == NULL)
        return -1;
    pthread_attr_t pa;
    pthread_attr_init(&pa);
    pthread_attr_setdetachstate(&pa, PTHREAD_CREATE_DETACHED);
    pthread_t tid;
    int err = pthread_create(&tid, &pa, dispatch_thread, ctp);
    pthread_attr_destroy(&pa);
    if (err) {
        errno = err;
        return -1;
    }
    return 0;
}
