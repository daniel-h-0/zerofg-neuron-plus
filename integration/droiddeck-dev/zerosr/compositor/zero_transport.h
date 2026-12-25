/* The host chooses one worker transport for the entire build. These choices
 * never change the requested model or enable a different estimator. */
#ifndef DD_ZERO_TRANSPORT_H
#define DD_ZERO_TRANSPORT_H
#if defined(DD_ZERO_PRIVATE) && defined(DD_ZERO_REPLAY)
#error "Select one Zero worker transport"
#endif

#if defined(DD_ZERO_PRIVATE)
# include "zero_app_config.h"
# include "zero_child.h"
# include "zero_metrics.h"
# define ZERO_LIVE_METRICS 1
# define ZERO_START_HTP() zero_spawn(0, NULL)
# define ZERO_START_HVX(h) zero_spawn((int)(h), NULL)
#elif defined(DD_ZERO_REPLAY)
# define ZERO_ROOT ""
# ifdef __cplusplus
extern "C" {
# endif
int private_htp(void);
int private_hvx(void);
# ifdef __cplusplus
}
# endif
# define ZERO_START_HTP() private_htp()
# define ZERO_START_HVX(h) private_hvx()
#else
/* Isolated developer build with pre-existing services. */
# define ZERO_ROOT "/data/user/0/com.droiddeck.launcher/files/jitter-trial/"
#endif

#ifndef JSR_CONF_PATH
# define JSR_CONF_PATH ZERO_ROOT "compositor.conf"
#endif
#ifndef JSR_SHM_DEFAULT
# define JSR_SHM_DEFAULT ZERO_ROOT "jitter-state.bin"
#endif
#define JSR_AUTOSKIP_DEFAULT ZERO_ROOT "auto-skip.state"
#define JSR_DUMP_DEFAULT ZERO_ROOT "dumps"
#endif
