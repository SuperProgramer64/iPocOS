#ifndef IPOCOS_SPAN_GEOMETRY_H
#define IPOCOS_SPAN_GEOMETRY_H

/* Use the previous scanline's edge. On these radii the products fit in 32 bits. */
static inline unsigned circle_next_edge(unsigned radius, unsigned dy, unsigned x)
{
    unsigned square = radius * radius - dy * dy;
    while (x * x > square)
        x--;
    while ((x + 1) * (x + 1) <= square)
        x++;
    return x;
}

#endif
