/* -*- C++ -*-
 *
 *  Parallel.h
 *
 *  Copyright (C) 2014-2019 jh10001 <jh10001@live.cn>
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */
#pragma once

#include <SDL2/SDL_cpuinfo.h>
#include <SDL2/SDL_thread.h>
#include <SDL2/SDL_timer.h>
#include <SDL2/SDL_atomic.h>

#include <assert.h>

namespace parallel {
#if defined(PSV)
  // Applications get three of the Vita's cores, but newlib's sysconf() cannot
  // report them, so SDL_GetCPUCount() returns 1 there.
  static const int thread_num = 3;
#else
  static const int thread_num = SDL_GetCPUCount();
#endif

  class ThreadPool {
    struct Thread {
      enum Status {
        IDLE, RUNNING, EXIT
      };
      SDL_Thread *thread;
      struct ThreadData {
        void(*body)(void *data);
        void *data;
        SDL_atomic_t status;
        SDL_sem *sem;
      } threadData;
    };
    Thread *threads = new Thread[thread_num];
    int threadNum = 0, threadCreated = 0;
    void createThread();
  public:
    ~ThreadPool();
    Thread* newThread(void(*func)(void *body), void* threadData);
    void sync();
  };

  extern ThreadPool threadPool;
  static int thread_clamp(int threadnum) {
    if (threadnum > thread_num) threadnum = thread_num;
    if (threadnum < 1) threadnum = 1;
    return threadnum;
  }

  template<typename Body>
  void For(const int first, const int last, const int step, const Body &body, const int scale = -1) {
    assert(step > 0);
    if (last > first) {
      static const int MINSCALE = 65536 * 4;
      int range = last - first;
      struct ThreadData {
        int lr[2];
        const Body *body;
      };
      int nthread = scale > 0 ? thread_clamp(scale / MINSCALE) : thread_num;
      if (range < nthread) nthread = range;
      typedef void(*FunctionBody)(void*);
      FunctionBody* funcs = new FunctionBody[nthread - 1];
      ThreadData *td = new ThreadData[nthread - 1];
      int ssize = range / nthread;
      int lend = last;
      int i = nthread;
      while (i > 1) {
        int lstart = lend - ssize;
        td[i - 2] = { { lstart, lend }, &body };
        funcs[i - 2] = [](void* ptr) {
          ThreadData &td = *((ThreadData*)ptr);
          for (int i = td.lr[0]; i < td.lr[1]; ++i) (*td.body)(i);};
        threadPool.newThread(funcs[i - 2], (void*)&td[i - 2]);
        lend = lstart;
        --i;
      }
      for (int i = first; i < lend; ++i) body(i);
      threadPool.sync();
      delete[] td;
      delete[] funcs;
    }
  }
}
