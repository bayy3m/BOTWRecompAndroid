// The C11 threads functions (call_once, mtx_*, cnd_*, thrd_*, tss_*) and getpwuid_r, for Android versions whose libc lacks them.
//
// Recent Turnip builds import them (the Mesa they come from takes them from libc when the NDK it was built with has <threads.h>),
// and dlopen of the driver then stops at the first one missing: 'cannot locate symbol "call_once"' on Android 10 (Black Shark 2,
// docs/ANDROID10-COMPAT.md section 11). Android's libc has the C11 threads from Android 11 (API 30); getpwuid_r came later.
//
// This file is compiled into libhook_impl.so (CMakeLists.txt), which adrenotools loads into the driver's linker namespace and which
// is global there (-z global), so these are the definitions the driver's imports bind to - the same way adreno_binder_compat.c
// provides the AIBinder function. Where the phone's libc has the real function this just calls it (looked up in libc.so itself, once,
// not through the global scope, which would find these again): what changes there is one indirect call. Only where libc lacks it
// does the pthread version below run.
//
// The types are the ones Android's <threads.h> uses (pthread's), and mtx_plain / mtx_recursive / mtx_timed are 1 / 2 / 4 there: the
// driver passes 1 at 60 of its 62 mtx_init calls (read from its machine code). <threads.h> is not included: at API 29 it declares
// these as unavailable.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#ifndef C11COMPAT_LIBC
#define C11COMPAT_LIBC "libc.so"
#endif
#define EXPORT __attribute__((visibility("default")))

typedef pthread_cond_t cnd_t;
typedef pthread_t thrd_t;
typedef pthread_key_t tss_t;
typedef pthread_mutex_t mtx_t;
typedef pthread_once_t once_flag;
typedef int (*thrd_start_t)(void *);
typedef void (*tss_dtor_t)(void *);
enum { mtx_plain = 1, mtx_recursive = 2, mtx_timed = 4 };
enum { thrd_success = 0, thrd_busy = 1, thrd_error = 2, thrd_nomem = 3, thrd_timedout = 4 };

// ---- the phone's own functions, when it has them -------------------------------------------------------------------------------
#ifdef C11COMPAT_TEST
int c11compat_forwarded;  // (test builds only: how many calls went to libc's own function)
#define COUNT_FORWARD() __atomic_fetch_add(&c11compat_forwarded, 1, __ATOMIC_RELAXED)
#else
#define COUNT_FORWARD() ((void)0)
#endif

static void *libc_handle(void) {
    static void *h;
    static int done;
    if (__atomic_load_n(&done, __ATOMIC_ACQUIRE)) return h;
    void *x = dlopen(C11COMPAT_LIBC, RTLD_NOW);  // (a second thread doing the same gets the same handle)
    __atomic_store_n(&h, x, __ATOMIC_RELAXED);
    __atomic_store_n(&done, 1, __ATOMIC_RELEASE);
    return x;
}

// REAL(type, name): the function libc.so itself defines under that name, or NULL. Looked up once per function.
#define REAL(T, NAME)                                                                       \
    ({                                                                                      \
        static T p_;                                                                        \
        static int d_;                                                                      \
        if (!__atomic_load_n(&d_, __ATOMIC_ACQUIRE)) {                                      \
            void *h_ = libc_handle();                                                       \
            __atomic_store_n(&p_, h_ ? (T)dlsym(h_, #NAME) : (T)0, __ATOMIC_RELAXED);       \
            __atomic_store_n(&d_, 1, __ATOMIC_RELEASE);                                     \
        }                                                                                   \
        __atomic_load_n(&p_, __ATOMIC_RELAXED);                                             \
    })

// ---- call_once -----------------------------------------------------------------------------------------------------------------
EXPORT void call_once(once_flag *flag, void (*func)(void)) {
    typedef void (*F)(once_flag *, void (*)(void));
    F r = REAL(F, call_once);
    if (r) {
        COUNT_FORWARD();
        r(flag, func);
    } else {
        pthread_once(flag, func);
    }
}

// ---- mutexes -------------------------------------------------------------------------------------------------------------------
EXPORT int mtx_init(mtx_t *m, int type) {
    typedef int (*F)(mtx_t *, int);
    F r = REAL(F, mtx_init);
    if (r) {
        COUNT_FORWARD();
        return r(m, type);
    }
    pthread_mutexattr_t a;
    if (pthread_mutexattr_init(&a) != 0) return thrd_error;
    pthread_mutexattr_settype(&a, (type & mtx_recursive) ? PTHREAD_MUTEX_RECURSIVE : PTHREAD_MUTEX_NORMAL);
    int rc = pthread_mutex_init(m, &a);
    pthread_mutexattr_destroy(&a);
    return rc == 0 ? thrd_success : thrd_error;
}

EXPORT int mtx_lock(mtx_t *m) {
    typedef int (*F)(mtx_t *);
    F r = REAL(F, mtx_lock);
    if (r) {
        COUNT_FORWARD();
        return r(m);
    }
    return pthread_mutex_lock(m) == 0 ? thrd_success : thrd_error;
}

EXPORT int mtx_trylock(mtx_t *m) {
    typedef int (*F)(mtx_t *);
    F r = REAL(F, mtx_trylock);
    if (r) {
        COUNT_FORWARD();
        return r(m);
    }
    int rc = pthread_mutex_trylock(m);
    return rc == 0 ? thrd_success : rc == EBUSY ? thrd_busy : thrd_error;
}

EXPORT int mtx_timedlock(mtx_t *m, const struct timespec *until) {
    typedef int (*F)(mtx_t *, const struct timespec *);
    F r = REAL(F, mtx_timedlock);
    if (r) {
        COUNT_FORWARD();
        return r(m, until);
    }
    int rc = pthread_mutex_timedlock(m, until);
    return rc == 0 ? thrd_success : rc == ETIMEDOUT ? thrd_timedout : thrd_error;
}

EXPORT int mtx_unlock(mtx_t *m) {
    typedef int (*F)(mtx_t *);
    F r = REAL(F, mtx_unlock);
    if (r) {
        COUNT_FORWARD();
        return r(m);
    }
    return pthread_mutex_unlock(m) == 0 ? thrd_success : thrd_error;
}

EXPORT void mtx_destroy(mtx_t *m) {
    typedef void (*F)(mtx_t *);
    F r = REAL(F, mtx_destroy);
    if (r) {
        COUNT_FORWARD();
        r(m);
    } else {
        pthread_mutex_destroy(m);
    }
}

// ---- condition variables -------------------------------------------------------------------------------------------------------
EXPORT int cnd_init(cnd_t *c) {
    typedef int (*F)(cnd_t *);
    F r = REAL(F, cnd_init);
    if (r) {
        COUNT_FORWARD();
        return r(c);
    }
    int rc = pthread_cond_init(c, NULL);
    return rc == 0 ? thrd_success : rc == ENOMEM ? thrd_nomem : thrd_error;
}

EXPORT int cnd_signal(cnd_t *c) {
    typedef int (*F)(cnd_t *);
    F r = REAL(F, cnd_signal);
    if (r) {
        COUNT_FORWARD();
        return r(c);
    }
    return pthread_cond_signal(c) == 0 ? thrd_success : thrd_error;
}

EXPORT int cnd_broadcast(cnd_t *c) {
    typedef int (*F)(cnd_t *);
    F r = REAL(F, cnd_broadcast);
    if (r) {
        COUNT_FORWARD();
        return r(c);
    }
    return pthread_cond_broadcast(c) == 0 ? thrd_success : thrd_error;
}

EXPORT int cnd_wait(cnd_t *c, mtx_t *m) {
    typedef int (*F)(cnd_t *, mtx_t *);
    F r = REAL(F, cnd_wait);
    if (r) {
        COUNT_FORWARD();
        return r(c, m);
    }
    return pthread_cond_wait(c, m) == 0 ? thrd_success : thrd_error;
}

EXPORT int cnd_timedwait(cnd_t *c, mtx_t *m, const struct timespec *until) {
    typedef int (*F)(cnd_t *, mtx_t *, const struct timespec *);
    F r = REAL(F, cnd_timedwait);
    if (r) {
        COUNT_FORWARD();
        return r(c, m, until);
    }
    int rc = pthread_cond_timedwait(c, m, until);
    return rc == 0 ? thrd_success : rc == ETIMEDOUT ? thrd_timedout : thrd_error;
}

EXPORT void cnd_destroy(cnd_t *c) {
    typedef void (*F)(cnd_t *);
    F r = REAL(F, cnd_destroy);
    if (r) {
        COUNT_FORWARD();
        r(c);
    } else {
        pthread_cond_destroy(c);
    }
}

// ---- threads -------------------------------------------------------------------------------------------------------------------
struct thrd_start {
    thrd_start_t func;
    void *arg;
};

static void *thrd_main(void *p) {
    struct thrd_start s = *(struct thrd_start *)p;
    free(p);
    return (void *)(intptr_t)s.func(s.arg);  // (thrd_join hands the int back)
}

EXPORT int thrd_create(thrd_t *t, thrd_start_t func, void *arg) {
    typedef int (*F)(thrd_t *, thrd_start_t, void *);
    F r = REAL(F, thrd_create);
    if (r) {
        COUNT_FORWARD();
        return r(t, func, arg);
    }
    struct thrd_start *s = malloc(sizeof *s);
    if (!s) return thrd_nomem;
    s->func = func;
    s->arg = arg;
    int rc = pthread_create(t, NULL, thrd_main, s);
    if (rc != 0) {
        free(s);
        return rc == ENOMEM ? thrd_nomem : thrd_error;
    }
    return thrd_success;
}

EXPORT int thrd_join(thrd_t t, int *res) {
    typedef int (*F)(thrd_t, int *);
    F r = REAL(F, thrd_join);
    if (r) {
        COUNT_FORWARD();
        return r(t, res);
    }
    void *rv = NULL;
    if (pthread_join(t, &rv) != 0) return thrd_error;
    if (res) *res = (int)(intptr_t)rv;
    return thrd_success;
}

EXPORT int thrd_detach(thrd_t t) {
    typedef int (*F)(thrd_t);
    F r = REAL(F, thrd_detach);
    if (r) {
        COUNT_FORWARD();
        return r(t);
    }
    return pthread_detach(t) == 0 ? thrd_success : thrd_error;
}

EXPORT thrd_t thrd_current(void) {
    typedef thrd_t (*F)(void);
    F r = REAL(F, thrd_current);
    if (r) {
        COUNT_FORWARD();
        return r();
    }
    return pthread_self();
}

EXPORT int thrd_equal(thrd_t a, thrd_t b) {
    typedef int (*F)(thrd_t, thrd_t);
    F r = REAL(F, thrd_equal);
    if (r) {
        COUNT_FORWARD();
        return r(a, b);
    }
    return pthread_equal(a, b);
}

EXPORT void thrd_yield(void) {
    typedef void (*F)(void);
    F r = REAL(F, thrd_yield);
    if (r) {
        COUNT_FORWARD();
        r();
    } else {
        sched_yield();
    }
}

EXPORT int thrd_sleep(const struct timespec *dur, struct timespec *rem) {
    typedef int (*F)(const struct timespec *, struct timespec *);
    F r = REAL(F, thrd_sleep);
    if (r) {
        COUNT_FORWARD();
        return r(dur, rem);
    }
    if (nanosleep(dur, rem) == 0) return 0;
    return errno == EINTR ? -1 : -2;  // (C11: -1 interrupted by a signal, another negative value on failure)
}

EXPORT __attribute__((noreturn)) void thrd_exit(int res) {
    typedef void (*F)(int);
    F r = REAL(F, thrd_exit);
    if (r) {
        COUNT_FORWARD();
        r(res);
    }
    pthread_exit((void *)(intptr_t)res);
}

// ---- thread-specific storage ---------------------------------------------------------------------------------------------------
EXPORT int tss_create(tss_t *k, tss_dtor_t dtor) {
    typedef int (*F)(tss_t *, tss_dtor_t);
    F r = REAL(F, tss_create);
    if (r) {
        COUNT_FORWARD();
        return r(k, dtor);
    }
    return pthread_key_create(k, dtor) == 0 ? thrd_success : thrd_error;
}

EXPORT void tss_delete(tss_t k) {
    typedef void (*F)(tss_t);
    F r = REAL(F, tss_delete);
    if (r) {
        COUNT_FORWARD();
        r(k);
    } else {
        pthread_key_delete(k);
    }
}

EXPORT void *tss_get(tss_t k) {
    typedef void *(*F)(tss_t);
    F r = REAL(F, tss_get);
    if (r) {
        COUNT_FORWARD();
        return r(k);
    }
    return pthread_getspecific(k);
}

EXPORT int tss_set(tss_t k, void *v) {
    typedef int (*F)(tss_t, void *);
    F r = REAL(F, tss_set);
    if (r) {
        COUNT_FORWARD();
        return r(k, v);
    }
    return pthread_setspecific(k, v) == 0 ? thrd_success : thrd_error;
}

// ---- getpwuid_r ----------------------------------------------------------------------------------------------------------------
// (Mesa asks for the home directory of the user to place its shader cache; without the function the driver does not load, and
// "no such user" is what it handles by looking elsewhere. Declared under another name and exported as getpwuid_r by the asm label,
// so it can't clash with <pwd.h>'s own declaration of it for newer API levels.)
struct passwd;
EXPORT int c11compat_getpwuid_r(uid_t uid, struct passwd *pwd, char *buf, size_t len, struct passwd **result) __asm__("getpwuid_r");
EXPORT int c11compat_getpwuid_r(uid_t uid, struct passwd *pwd, char *buf, size_t len, struct passwd **result) {
    typedef int (*F)(uid_t, struct passwd *, char *, size_t, struct passwd **);
    F r = REAL(F, getpwuid_r);
    if (r) {
        COUNT_FORWARD();
        return r(uid, pwd, buf, len, result);
    }
    (void)pwd;
    (void)buf;
    (void)len;
    (void)uid;
    if (result) *result = NULL;
    return 0;
}
