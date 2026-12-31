from collections import deque
import threading


class Empty(Exception):
    pass


class Full(Exception):
    pass


class Queue:
    def __init__(self, maxsize=0):
        self.maxsize, self._left = maxsize, 0
        self._start()

    def _start(self):
        self._q = deque()
        self._put, self._get = self._q.append, self._q.popleft

    def qsize(self):
        return len(self._q)

    def empty(self):
        return not self._q

    def full(self):
        return 0 < self.maxsize <= len(self._q)

    def put(self, x, block=True, timeout=None):
        if self.full():
            threading._again()
            if self.full():
                raise Full()
        self._put(x)
        self._left += 1

    def get(self, block=True, timeout=None):
        if not self._q:
            if not block or timeout is not None:
                raise Empty()
            threading._park()   # this thread goes on when there's something to do
        return self._get()

    def put_nowait(self, x):
        self.put(x, False)

    def get_nowait(self):
        return self.get(False)

    def task_done(self):
        self._left -= 1

    def join(self):
        if self._left > 0:
            threading._again()
        if self._left > 0:
            raise RuntimeError("this would wait forever: threads run one after the other here")


class LifoQueue(Queue):
    def _start(self):
        self._q = []
        self._put, self._get = self._q.append, self._q.pop


class PriorityQueue(Queue):
    def _start(self):
        from heapq import heappop, heappush

        self._q = []
        self._put, self._get = lambda x: heappush(self._q, x), lambda: heappop(self._q)


SimpleQueue = Queue
