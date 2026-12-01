/* pffft on its own: ordered vs unordered real forward FFT, thread CPU time per transform. */
#include <stdio.h>
#include <time.h>
#include "pffft.h"
static double now(){struct timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec+1e-9*t.tv_nsec;}
int main(){for(int n=2048;n<=16384;n*=2){PFFFT_Setup*s=pffft_new_setup(n,PFFFT_REAL);float*a=pffft_aligned_malloc(4*n),*b=pffft_aligned_malloc(4*n),*w=pffft_aligned_malloc(4*n);
for(int i=0;i<n;i++)a[i]=(float)(i%7)-3;int R=200;double t0=now();for(int r=0;r<R;r++)pffft_transform_ordered(s,a,b,w,PFFFT_FORWARD);double t1=now();for(int r=0;r<R;r++)pffft_transform(s,a,b,w,PFFFT_FORWARD);double t2=now();
printf("N %5d  ordered %7.1f us  unordered %7.1f us  (reorder %.0f%%)\n",n,1e6*(t1-t0)/R,1e6*(t2-t1)/R,100*((t1-t0)-(t2-t1))/(t1-t0));}return 0;}
