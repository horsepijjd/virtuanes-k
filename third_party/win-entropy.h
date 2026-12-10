/* The private wolfEntropy build uses the same guarded clock as the seed provider. */
unsigned __int64 WinNetEntropyClock(void);
#define CUSTOM_ENTROPY_TIMEHIRES WinNetEntropyClock
