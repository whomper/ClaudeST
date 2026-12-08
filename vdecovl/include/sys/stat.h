/* sys/stat.h for VDEC.OVL */
#include <sys/types.h>
struct stat { off_t st_size; int st_mode; };
#define S_IRUSR 0400
#define S_IWUSR 0200
