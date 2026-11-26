#ifndef DUCHAMP_ORIENTATION_H
#define DUCHAMP_ORIENTATION_H
#include <stdint.h>
#include <math.h>

/* iOS 16 CMDeviceOrientation values, checked against its string table.
 * Its HID decoder subtracts 100 from OrientationDeviceOrientationUsage. */
enum duchamp_pose {
	DUCHAMP_Y_NEGATIVE=1, DUCHAMP_Y_POSITIVE=2,
	DUCHAMP_X_NEGATIVE=3, DUCHAMP_X_POSITIVE=4,
	DUCHAMP_Z_NEGATIVE=5, DUCHAMP_Z_POSITIVE=6
};
struct duchamp_orientation {
	unsigned current, candidate;
	int64_t since_ns, last_ns;
};

static inline unsigned duchamp_orientation_pose(const double g[3])
{
	double magnitude=0;
	for(unsigned i=0;i<3;i++) {
		if(!isfinite(g[i])) return 0;
		magnitude+=g[i]*g[i];
	}
	/* Reject freefall/impact rather than turning acceleration into a pose. */
	if(magnitude<0.49 || magnitude>1.69) return 0;
	unsigned axis=0;
	for(unsigned i=1;i<3;i++) if(fabs(g[i])>fabs(g[axis])) axis=i;
	if(fabs(g[axis])<0.80) return 0;
	static const unsigned negative[3]={DUCHAMP_X_NEGATIVE,DUCHAMP_Y_NEGATIVE,DUCHAMP_Z_NEGATIVE};
	static const unsigned positive[3]={DUCHAMP_X_POSITIVE,DUCHAMP_Y_POSITIVE,DUCHAMP_Z_POSITIVE};
	return g[axis]<0 ? negative[axis] : positive[axis];
}

static inline unsigned duchamp_orientation_update(struct duchamp_orientation *state,
    const double g[3],int64_t now_ns)
{
	if(now_ns<=state->last_ns) return 0;
	state->last_ns=now_ns;
	unsigned pose=duchamp_orientation_pose(g);
	if(!pose || pose==state->current) {state->candidate=0;return 0;}
	if(pose!=state->candidate) {state->candidate=pose;state->since_ns=now_ns;return 0;}
	if(now_ns-state->since_ns<200000000) return 0;
	state->current=pose;state->candidate=0;
	return pose;
}
#endif
