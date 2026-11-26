#include <assert.h>
#include "span-geometry.h"

int main(void)
{
    unsigned r = 2160;
    unsigned x = 0;
    for (unsigned y = r; y > 0; y--) {
        x = circle_next_edge(r, y - 1, x);
        unsigned n = r*r - (y-1)*(y-1);
        assert(x*x <= n && (x+1)*(x+1) > n);
    }
    x = r;
    for (unsigned y = 1; y <= r; y++) {
        x = circle_next_edge(r, y, x);
        unsigned n = r*r - y*y;
        assert(x*x <= n && (x+1)*(x+1) > n);
    }
}
