/* A list of vblanks as the command line gives it ("200,500,990-1010"): --dump-at's. */
#ifndef PORT_VBLANK_LIST_H
#define PORT_VBLANK_LIST_H

/* 1 when the list names vblank v (a number, or a range A-B, both ends in it); 0 when not, or the list is not
   such a list (vblank_list_valid says which) */
int vblank_list_has(const char *list, long long v);
/* 1 when the list is numbers and ranges A-B (A <= B) separated by commas, nothing else */
int vblank_list_valid(const char *list);

#endif
