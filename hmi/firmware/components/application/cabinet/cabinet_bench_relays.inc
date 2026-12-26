/* Synthetic fourth bench case, excluded from live and private builds. */
static const char *const example_rooms[]={"Bedroom","Hall","Kitchen","Study"};
#define SAMPLE_ROW(num,board,port,blind,direction,room_name,term) \
    {.id="R" #num,.relay="R" #num,.phase="L2",.fid="F2",.breaker="B2.6", \
     .address="S" #board "/O" #port,.meter="M1",.metered=CAB_YES,.motor=true, \
     .icon=CI_BLIND,.name="Blind " #blind " - " direction,.location=room_name,.room=room_name, \
     .terms="r" #num " s" #board "o" #port " l2 f2 b26 m1 blind " #blind " " term}
#define EXAMPLE(up,down,board,a,b,n,room_name,term) \
    SAMPLE_ROW(up,board,a,n,"Up",room_name,term " up"), \
    SAMPLE_ROW(down,board,b,n,"Down",room_name,term " down")
static const cab_record_t example_outputs[]={
    EXAMPLE(1,2,1,1,2,1,"Kitchen","kitchen"),
    EXAMPLE(3,4,1,3,4,2,"Hall","hall"),
    EXAMPLE(5,6,1,5,6,3,"Bedroom","bedroom"),
    EXAMPLE(7,8,1,7,8,4,"Study","study"),
    EXAMPLE(9,10,1,9,10,5,"Kitchen","kitchen"),
    EXAMPLE(11,12,1,11,12,6,"Hall","hall"),
    EXAMPLE(13,14,1,13,14,7,"Bedroom","bedroom"),
    EXAMPLE(15,16,1,15,16,8,"Study","study"),
    EXAMPLE(17,18,2,1,2,9,"Kitchen","kitchen"),
    EXAMPLE(19,20,2,3,4,10,"Hall","hall"),
    EXAMPLE(21,22,2,5,6,11,"Bedroom","bedroom"),
    EXAMPLE(23,24,2,7,8,12,"Study","study"),
    EXAMPLE(25,26,2,9,10,13,"Kitchen","kitchen"),
    EXAMPLE(27,28,2,11,12,14,"Hall","hall"),
    EXAMPLE(29,30,2,13,14,15,"Bedroom","bedroom"),
    EXAMPLE(31,32,2,15,16,16,"Study","study"),
    EXAMPLE(33,34,3,1,2,17,"Kitchen","kitchen"),
    EXAMPLE(35,36,3,3,4,18,"Hall","hall"),
    EXAMPLE(37,38,3,5,6,19,"Bedroom","bedroom"),
    EXAMPLE(39,40,3,7,8,20,"Study","study"),
    EXAMPLE(41,42,3,9,10,21,"Kitchen","kitchen"),
    EXAMPLE(43,44,3,11,12,22,"Hall","hall"),
    EXAMPLE(45,46,3,13,14,23,"Bedroom","bedroom"),
    EXAMPLE(47,48,3,15,16,24,"Study","study"),
    EXAMPLE(49,50,4,1,2,25,"Study","study"),
    EXAMPLE(51,52,4,3,4,26,"Hall","hall"),
    EXAMPLE(53,54,4,5,6,27,"Bedroom","bedroom"),
    EXAMPLE(55,56,4,7,8,28,"Kitchen","kitchen"),
    EXAMPLE(57,58,4,9,10,29,"Kitchen","kitchen"),
    EXAMPLE(59,60,4,11,12,30,"Hall","hall")
};
#undef SAMPLE_ROW
#undef EXAMPLE
static const cab_catalog_t relay_example={"BENCH",example_outputs,
    sizeof example_outputs/sizeof *example_outputs,example_rooms,sizeof example_rooms/sizeof *example_rooms};
