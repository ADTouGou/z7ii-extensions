/* Profiles are selected using the grayscale mean before input compensation. */
enum { PORTRAIT_DIM_MEAN=42 };
static const int coarse_dim_head[3]={304,80,192};
static const int fine_dim_head[2]={128,48};
struct portrait_dim_profile {
    unsigned cutoff,target,cap;
    int coarse[3],fine[2],coarse_box[4],fine_box[4],margin,coarse_agree;
};
static const struct portrait_dim_profile portrait_dim_profiles[]={
    {18,96,1280,{360,336,108},{96,-6},{0,12,8,-4},{0,4,0,0},192,-36},
    {29,96,1280,{192,120,168},{166,0},{0,12,0,0},{16,16,0,0},192,0},
};
#ifndef Z72_SUBJECT_AF_SLAVE
static unsigned portrait_profile(unsigned mean)
{
    if (!mean || mean>PORTRAIT_DIM_MEAN) return 0;
    for (unsigned i=0;i<sizeof(portrait_dim_profiles)/sizeof(portrait_dim_profiles[0]);++i)
        if (mean<=portrait_dim_profiles[i].cutoff) return 2+i;
    return 1;
}
#endif
