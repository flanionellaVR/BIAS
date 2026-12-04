# Thread affinity

`ThreadAffinityService::assignThreadAffinity(isImageGrabber, cameraNumber)` in `src/gui/affinity.cpp` pins the calling thread on Windows. Image grabber threads get one processor per camera. Other threads (the camera window, the ufmf background threads) get the processors that no grabber uses.

## Change

The old loop ran `i < sizeof(DWORD_PTR)`, so only processors 0 to 7 were considered, and the lowest one first. It also built the mask with `1<<i` in `int`, which is undefined for `i >= 32`.

Now the loop runs over all `8*sizeof(DWORD_PTR)` bits (64 on 64-bit Windows), from the highest bit down, and shifts in `DWORD_PTR`. The grabbers therefore get the highest numbered processors in the process affinity mask. Processor 0 serves most interrupts on Windows, so it is kept for other threads.

## Pitfalls

- `GetProcessAffinityMask` covers one processor group only. On machines with more than 64 logical processors, only the group of the process is used.
- If there are more cameras than available processors, the remaining cameras share the last assigned processor (unchanged).

## Testing

Start capture with one or more cameras and check in Task Manager or Process Explorer (thread affinity) that the grabber threads run on the highest processors.
