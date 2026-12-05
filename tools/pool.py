"""A pool of workers for the build scripts (tools/recomp.py, tools/rel_modules.py):
multiprocessing's process pool where there is one, else a pool of threads.

Android has no POSIX named semaphores (sem_open), which multiprocessing's process pools need,
so there (the Android app building a game's code on the phone, sys.platform == 'android') the
work runs on threads: the same results, with the work functions taking turns on Python's lock.

Usage:  from pool import process_pool
        with process_pool(n) as p: results = p.map(fn, items)
"""
import multiprocessing
import sys


def process_pool(n):
    """A Pool of n workers (map, imap, ... as multiprocessing.Pool's)."""
    if sys.platform == 'android':
        from multiprocessing.pool import ThreadPool
        return ThreadPool(n)
    return multiprocessing.Pool(n)


if __name__ == '__main__':
    sys.exit(__doc__)
