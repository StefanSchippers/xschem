/* File: xinit.c
 *
 * This file is part of XSCHEM,
 * a schematic capture and Spice/Vhdl/Verilog netlisting tool for circuit
 * simulation.
 * Copyright (C) 1998-2026 Stefan Frederik Schippers
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include "xschem.h"
#ifdef __unix__
#include <pwd.h> /* getpwuid */
#endif

static int init_done=0; /* 20150409 to avoid double call by Xwindows close and TclExitHandler */
static XSetWindowAttributes winattr;
static Tk_Window  tkwindow, mainwindow;
static XWMHints *hints_ptr;
static Window topwindow;
static XColor xcolor_exact,xcolor;
typedef int myproc(
             ClientData clientData,
             Tcl_Interp *interp,
             int argc,
             const char *argv[]);

static Ptr_hashtable fork_table = {NULL, 0};
static int fork_hash_size = 6247;

/* variables for handling multiple windows/tabs */
static Xschem_ctx *save_xctx[MAX_NEW_WINDOWS]; /* save pointer to current schematic context structure */
/* ==0 if no additional windows/tabs, ==1 if one additional window/tab, ... */
static int window_count = 0;
static int last_created_window = -1;
static Xschem_ctx *old_xctx;

/* ----------------------------------------------------------------------- */
/* EWMH message handling routines 20071027... borrowed from wmctrl code */
/* ----------------------------------------------------------------------- */
#define _NET_WM_STATE_REMOVE        0    /* remove/unset property */
#define _NET_WM_STATE_ADD           1    /* add/set property */
#define _NET_WM_STATE_TOGGLE        2    /* toggle property  */

static int client_msg(Display *disp, Window win, char *msg, /* {{{ */
        unsigned long data0, unsigned long data1,
        unsigned long data2, unsigned long data3,
        unsigned long data4) {
    XEvent event;
    long mask = SubstructureRedirectMask | SubstructureNotifyMask;

    event.xclient.type = ClientMessage;
    event.xclient.serial = 0;
    event.xclient.send_event = True;
    event.xclient.message_type = XInternAtom(disp, msg, False);
    event.xclient.window = win;
    event.xclient.format = 32;
    event.xclient.data.l[0] = data0;
    event.xclient.data.l[1] = data1;
    event.xclient.data.l[2] = data2;
    event.xclient.data.l[3] = data3;
    event.xclient.data.l[4] = data4;

    if (XSendEvent(disp, DefaultRootWindow(disp), False, mask, &event)) {
        return EXIT_SUCCESS;
    }
    else {
        info("Cannot send %s event.\n", msg);
        return EXIT_FAILURE;
    }
}/*}}}*/

Xschem_ctx **get_save_xctx(void)
{
  return save_xctx;
}

char *get_window_path(int i)
{
  if(i >=0 && i < MAX_NEW_WINDOWS && save_xctx[i] && save_xctx[i]->current_win_path)
    return save_xctx[i]->current_win_path;
  else
    return "";
}

Xschem_ctx *get_old_xctx(void)
{
  return old_xctx;
}


int get_last_created_window(void)
{
  return last_created_window;
}

char *get_last_created_window_path(void)
{
  return get_window_path(last_created_window);
}

int get_window_count(void)
{
  return window_count;
}

static int window_state (Display *disp, Window win, char *arg) {/*{{{*/
    char arg_copy[256]; /* overflow safe */
    unsigned long action;
    int i;
    Atom prop1 = 0;
    Atom prop2 = 0;
    char *p1, *p2;
    const char *argerr = "expects a list of comma separated parameters: "
                         "\"(remove|add|toggle),<PROP1>[,<PROP2>]\"\n";

    char tmp_prop1[256], tmp1[256]; /* overflow safe */
    char tmp_prop2[256], tmp2[256]; /* overflow safe */


    if (!arg || strlen(arg) == 0) {
        fputs(argerr, errfp);
        return EXIT_FAILURE;
    }
    dbg(1,("window_state() , win=0x%x arg=%s\n", (int)win, arg));
    my_strncpy(arg_copy, arg, S(arg_copy));
    if ((p1 = strchr(arg_copy, ','))) {

        *p1 = '\0';

        /* action */
        if (strcmp(arg_copy, "remove") == 0) {
            action = _NET_WM_STATE_REMOVE;
        }
        else if (strcmp(arg_copy, "add") == 0) {
            action = _NET_WM_STATE_ADD;
        }
        else if (strcmp(arg_copy, "toggle") == 0) {
            action = _NET_WM_STATE_TOGGLE;
        }
        else {
            fputs("Invalid action. Use either remove, add or toggle.\n", errfp);
            return EXIT_FAILURE;
        }
        p1++;

        /* the second property */
        if ((p2 = strchr(p1, ','))) {
            *p2 = '\0';
            p2++;
            if (strlen(p2) == 0) {
                fputs("Invalid zero length property.\n", errfp);
                return EXIT_FAILURE;
            }
            for( i = 0; p2[i]; ++i) tmp2[i] = (char)toupper( p2[i] );
            tmp2[i] = '\0';
            my_snprintf(tmp_prop2, S(tmp_prop2), "_NET_WM_STATE_%s", tmp2);
            prop2 = XInternAtom(disp, tmp_prop2, False);
        }

        /* the first property */
        if (strlen(p1) == 0) {
            fputs("Invalid zero length property.\n", errfp);
            return EXIT_FAILURE;
        }
        for( i = 0; p1[i]; ++i) tmp1[i] = (char)toupper( p1[i] );
        tmp1[i] = '\0';
        my_snprintf(tmp_prop1, S(tmp_prop1), "_NET_WM_STATE_%s", tmp1);
        prop1 = XInternAtom(disp, tmp_prop1, False);
        dbg(1, ("window_state(): issuing client_msg((disp, win, \"_NET_WM_STATE\", %d, %d, %d\n",
            action, prop1, prop2));

        return client_msg(disp, win, "_NET_WM_STATE",
            action, (unsigned long)prop1, (unsigned long)prop2, 0, 0);
    }
    else {
        fputs(argerr, errfp);
        return EXIT_FAILURE;
    }
}/*}}}*/

/* ----------------------------------------------------------------------- */

/* used to set icon */
void windowid(const char *win_path)
{
#ifdef __unix__
  int i;
#endif
  Display *display;
  Tk_Window mainwindow;

  unsigned int ww;
  Window framewin, rootwindow, parent_of_topwindow;
  Window *framewin_child_ptr=NULL;
  unsigned int framewindow_nchildren;

  dbg(1, ("windowid(): win_path=%s\n", win_path));
  framewindow_nchildren =0;
  mainwindow=Tk_MainWindow(interp);
  display = Tk_Display(mainwindow);
  tclvareval("winfo id ", win_path, NULL);
  sscanf(tclresult(), "0x%x", (unsigned int *) &ww);
  framewin = ww;
  XQueryTree(display, framewin, &rootwindow, &parent_of_topwindow, &framewin_child_ptr, &framewindow_nchildren);
  dbg(1,("framewinID=%x\n", (unsigned int) framewin));
  dbg(1,("framewin nchilds=%d\n", (unsigned int)framewindow_nchildren));
  dbg(1,("framewin parentID=%x\n", (unsigned int) parent_of_topwindow));
  if (framewindow_nchildren==0) dbg(1, ("no framewin child\n"));
  else dbg(1, ("framewin child 0=%x\n", (unsigned int)framewin_child_ptr[0]));
  if (framewin_child_ptr!=NULL)
    XFree(framewin_child_ptr);
  /* here I create the icon pixmap,to be used when iconified,  */
#ifdef __unix__
  (void) i; /* necessary since in optimized code (-O2 compiler flag) dbg() is wiped out */
  if(!cad_icon_pixmap) {
    i=XpmCreatePixmapFromData(display,framewin, cad_icon,&cad_icon_pixmap, &cad_icon_mask, NULL);
    dbg(1, ("windowid(): creating icon pixmap returned: %d\n",i));
  }
  hints_ptr = XAllocWMHints();
  hints_ptr->icon_pixmap = cad_icon_pixmap ;
  hints_ptr->icon_mask = cad_icon_mask ;
  hints_ptr->flags = IconPixmapHint | IconMaskHint;
  XSetWMHints(display, parent_of_topwindow, hints_ptr);
  XFree(hints_ptr);
#endif
  Tcl_SetResult(interp,"",TCL_STATIC);
}

static int err(Display *display, XErrorEvent *xev)
{
 int l=250;
#ifdef __unix__
 char s[1024];  /* overflow safe 20161122 */
 XGetErrorText(display, xev->error_code, s,l);
 dbg(1, ("err(): Err %d :%s maj=%d min=%d\n", xev->error_code, s, xev->request_code,
          xev->minor_code));
#endif
 return 0;
}

static unsigned int  find_best_color(char colorname[])
{
#ifdef __unix__
 int i;
 double distance=10000000000.0, dist, r, g, b, red, green, blue;
 double deltar,deltag,deltab;
 unsigned int idx;
/*  dbg(1, "find_best_color() start: %g\n", timer(1)); */

 if( XAllocNamedColor(display, colormap, colorname, &xcolor_exact, &xcolor) ==0 )
 {
  for(i=0;i<=255; ++i) {
    xctx->xcolor_array[i].pixel=i;
    XQueryColor(display, colormap, xctx->xcolor_array+i);
  }
  /* debug ... */
  dbg(2, ("find_best_color(): Server failed to allocate requested color, finding substitute\n"));
  XLookupColor(display, colormap, colorname, &xcolor_exact, &xcolor);
  red = xcolor.red; green = xcolor.green; blue = xcolor.blue;
  idx=0;
  for(i = 0;i<=255; ++i)
  {
   r = xctx->xcolor_array[i].red ; g = xctx->xcolor_array[i].green ; b = xctx->xcolor_array[i].blue;
   deltar = (r - red);deltag = (g - green);deltab = (b - blue);
   dist = deltar*deltar + deltag*deltag + deltab*deltab;
   if( dist <= distance )
   {
    idx = i;
    distance = dist;
   }
  }
 }
 else
 {
  /*XLookupColor(display, colormap, colorname, &xcolor_exact, &xcolor); */
  idx = (int)xcolor.pixel;
 }
 /* dbg(1, "find_best_color() return: %g\n", timer(1)); */
 return idx;
#else
 Tk_Window mainwindow = Tk_MainWindow(interp);
 XColor *xc = Tk_GetColor(interp, mainwindow, colorname);
 /* if (XAllocColor(display, colormap, xc)) return(xc->pixel); */
 return xc->pixel;
#endif
}


static void init_color_array(double dim, double dim_bg)
{
 char s[256]; /* overflow safe 20161122 */
 int i;
 unsigned int r, g, b;
 double tmp_dim;

 for(i=0;i<cadlayers; ++i) {
   my_snprintf(s, S(s), "lindex $tctx::colors %d",i);
   tcleval(s);
   dbg(2, ("init_color_array(): color:%s\n",tclresult()));

   sscanf(tclresult(), "#%02x%02x%02x", &r, &g, &b);
   if(i == BACKLAYER) tmp_dim = dim_bg;
   else tmp_dim = dim;
   if(tmp_dim>=0.) {
     r +=(int)((51.-r/5.)*tmp_dim);
     g +=(int)((51.-g/5.)*tmp_dim);
     b +=(int)((51.-b/5.)*tmp_dim);
   } else {
     r +=(int)((r/5.)*tmp_dim);
     g +=(int)((g/5.)*tmp_dim);
     b +=(int)((b/5.)*tmp_dim);
   }
   /* info("init_color_array: colors: %.16g %.16g %.16g dim=%.16g c=%d\n", r, g, b, dim, i); */
   if(r>0xff) r=0xff;
   if(g>0xff) g=0xff;
   if(b>0xff) b=0xff;
   my_snprintf(s, S(s), "#%02x%02x%02x", r, g, b);
   my_strdup(_ALLOC_ID_, &xctx->color_array[i], s);
 }
}

void init_pixdata()/* populate xctx->fill_type array that is used in create_gc() to set fill styles */
{
 int i,j, full, empty;
 const char *tclpixdata;
 const char *tclword;
 int found_data;

 for(i=0;i<cadlayers; ++i) {
   tclpixdata = Tcl_GetVar2(interp, "pixdata", my_itoa(i), TCL_GLOBAL_ONLY);
   dbg(1, ("pixdata(%d)=%s\n", i, tclpixdata));
   full=1; empty=1;
   for(j=0;j<32; ++j) {
     found_data = 0;
     if(tclpixdata) {
       tclvareval("lindex {", tclpixdata, "} ", my_itoa(j >> 1), NULL);
       tclword = tclresult();
       if(tclword[0]) {
         unsigned int word;
         unsigned char byte;
         sscanf(tclword, "%x", &word);
         if(j%2) byte = word & 0xff;
         else    byte = (word >> 8) & 0xff;
         dbg(1, ("byte=%02x\n", byte));
         found_data = 1;
         pixdata[i][j] = byte;
       }
     }
     if(!found_data) {
       if(i<sizeof(pixdata_init)/sizeof(pixdata_init[0]))
         pixdata[i][j] = pixdata_init[i][j];
       else
         pixdata[i][j] = 0x00;
     }
     if(pixdata[i][j]!=0xff) full=0;
     if(pixdata[i][j]!=0x00) empty=0;
   }
   if(full) xctx->fill_type[i] = 2;
   else if(empty) xctx->fill_type[i] = 0;
   else xctx->fill_type[i]=1;
   if(rainbow_colors && i>5) xctx->fill_type[i]=2; /* 20171212 solid fill style */
   /*info("fill_type[%d]= %d\n", i, xctx->fill_type[i]); */
 }
}

void free_xschem_data()
{
  int i;
  xctx->delete_undo();
  free_simdata();

  my_free(_ALLOC_ID_, &xctx->node_table);
  my_free(_ALLOC_ID_, &xctx->hilight_table);

  my_free(_ALLOC_ID_, &xctx->wire);
  my_free(_ALLOC_ID_, &xctx->text);
  my_free(_ALLOC_ID_, &xctx->inst);
  for(i=0;i<cadlayers; ++i) {
    my_free(_ALLOC_ID_, &xctx->rect[i]);
    my_free(_ALLOC_ID_, &xctx->line[i]);
    my_free(_ALLOC_ID_, &xctx->poly[i]);
    my_free(_ALLOC_ID_, &xctx->arc[i]);
  }
  my_free(_ALLOC_ID_, &xctx->sym);
  my_free(_ALLOC_ID_, &xctx->rect);
  my_free(_ALLOC_ID_, &xctx->line);
  my_free(_ALLOC_ID_, &xctx->poly);
  my_free(_ALLOC_ID_, &xctx->arc);
  my_free(_ALLOC_ID_, &xctx->rects);
  my_free(_ALLOC_ID_, &xctx->polygons);
  my_free(_ALLOC_ID_, &xctx->arcs);
  my_free(_ALLOC_ID_, &xctx->lines);
  my_free(_ALLOC_ID_, &xctx->maxr);
  my_free(_ALLOC_ID_, &xctx->maxp);
  my_free(_ALLOC_ID_, &xctx->maxa);
  my_free(_ALLOC_ID_, &xctx->maxl);
  my_free(_ALLOC_ID_, &xctx->sel_array);
  for(i=0;i<CADMAXHIER; ++i) {
    if(xctx->portmap[i].table) str_hash_free(&xctx->portmap[i]);
    if(xctx->sch[i]) my_free(_ALLOC_ID_, &xctx->sch[i]);
    if(xctx->sch_path[i]) my_free(_ALLOC_ID_, &xctx->sch_path[i]);
    if(xctx->hier_attr[i].templ) my_free(_ALLOC_ID_, &xctx->hier_attr[i].templ);
    if(xctx->hier_attr[i].prop_ptr) my_free(_ALLOC_ID_, &xctx->hier_attr[i].prop_ptr);
    if(xctx->hier_attr[i].symname) my_free(_ALLOC_ID_, &xctx->hier_attr[i].symname);
    if(xctx->hier_attr[i].sym_extra) my_free(_ALLOC_ID_, &xctx->hier_attr[i].sym_extra);
  }

  my_free(_ALLOC_ID_, &xctx->gridpoint);
  my_free(_ALLOC_ID_, &xctx->biggridpoint);
  my_free(_ALLOC_ID_, &xctx->gc);
  my_free(_ALLOC_ID_, &xctx->gcstipple);
  for(i=0;i<cadlayers; ++i) my_free(_ALLOC_ID_, &xctx->color_array[i]);
  my_free(_ALLOC_ID_, &xctx->color_array);
  my_free(_ALLOC_ID_, &xctx->enable_layer);
  my_free(_ALLOC_ID_, &xctx->active_layer);
  my_free(_ALLOC_ID_, &xctx->top_path);
  my_free(_ALLOC_ID_, &xctx->current_win_path);
  my_free(_ALLOC_ID_, &xctx->fill_type);
  my_free(_ALLOC_ID_, &xctx->format);
  my_free(_ALLOC_ID_, &xctx->custom_format);
  my_free(_ALLOC_ID_, &xctx->infowindow_text);
  my_free(_ALLOC_ID_, &xctx);
}

void create_gc(void)
{
  int i;
  for(i=0;i<cadlayers; ++i)
  {
    pixmap[i] = XCreateBitmapFromData(display, xctx->window, (char*)(pixdata[i]),16,16);
    xctx->gc[i] = XCreateGC(display,xctx->window,0L,NULL);
    xctx->gcstipple[i] = XCreateGC(display,xctx->window,0L,NULL);
    XSetStipple(display,xctx->gcstipple[i],pixmap[i]);
    if(xctx->fill_type[i]==2)  XSetFillStyle(display,xctx->gcstipple[i],FillSolid);
    else XSetFillStyle(display,xctx->gcstipple[i],FillStippled);
  }
}

void free_gc()
{
  int i;
  for(i=0;i<cadlayers; ++i) {
    XFreeGC(display,xctx->gc[i]);
    XFreeGC(display,xctx->gcstipple[i]);
    xctx->gc[i] = 0;
    xctx->gcstipple[i] = 0;
  }
}

void alloc_xschem_data(const char *top_path, const char *win_path)
{
  int i, j;

  xctx = my_calloc(_ALLOC_ID_, 1, sizeof(Xschem_ctx));
  xctx->cur_undo_ptr = 0;
  xctx->saved_cur_undo_ptr = 0;
  xctx->head_undo_ptr = 0;
  xctx->tail_undo_ptr = 0;
  xctx->undo_dirname = NULL;
  xctx->infowindow_text = NULL;
  xctx->intuitive_interface = 0;


  if(!strcmp(tclgetvar("undo_type"), "memory") || !strcmp(tclgetvar("undo_type"), "1")) {
    xctx->undo_type = 1; /* memory undo */
    xctx->push_undo = mem_push_undo;
    xctx->pop_undo = mem_pop_undo;
    xctx->delete_undo = mem_delete_undo;
    xctx->clear_undo = mem_clear_undo;
  } else {
    xctx->undo_type = 0; /* disk undo */
    xctx->push_undo = push_undo;
    xctx->pop_undo = pop_undo;
    xctx->delete_undo = delete_undo;
    xctx->clear_undo = clear_undo;
  }
  xctx->undo_initialized = 0;
  xctx->uslot = NULL;
  xctx->zoom=CADINITIALZOOM;
  xctx->mooz=1/CADINITIALZOOM;
  xctx->xorigin=CADINITIALX;
  xctx->yorigin=CADINITIALY;
  xctx->raw = NULL;
  xctx->extra_raw_arr = NULL;
  xctx->extra_raw_size = 0;
  xctx->extra_raw_n = 0;
  xctx->extra_idx = 0;
  xctx->extra_prev_idx = 0;
  xctx->graph_master = -1;
  xctx->graph_cursor1_x = 0;
  xctx->graph_cursor2_x = 0;
  xctx->graph_flags = 0;
  xctx->graph_top = 0;
  xctx->graph_bottom = 0;
  xctx->graph_left = 0;
  xctx->graph_lastsel = -1;
  xctx->graph_struct.hilight_wave = -1; /* index of wave */
  xctx->wires = 0;
  xctx->instances = 0;
  xctx->symbols = 0;
  xctx->sym_txt = 1;
  xctx->texts = 0;
  xctx->schprop = NULL;     /* SPICE */
  xctx->schtedaxprop=NULL;  /* tEDAx */
  xctx->schvhdlprop=NULL;   /* vhdl property string */
  xctx->schsymbolprop=NULL; /* symbol property string */
  xctx->schverilogprop=NULL;/* verilog */
  xctx->schspectreprop=NULL;/* spectre / VACASK */
  xctx->version_string = NULL;
  xctx->header_text = NULL;
  xctx->rectcolor= 4;  /* this is the current layer when xschem started. */
  xctx->ev_precision= 4;  /* copied from TCL ev_precision var in draw() and draw_graph() */
  xctx->currsch = 0;
  xctx->constr_mv = 0; /* constrained move (vertical (2) / horizontal (1) ) */
  xctx->ui_state = 0;
  xctx->ui_state2 = 0;
  xctx->lw = 0.0;
  xctx->min_lw = 0;
  xctx->need_reb_sel_arr = 1;
  xctx->lastsel = 0;
  xctx->maxsel = 0;
  xctx->prep_net_structs = 0;
  xctx->prep_hi_structs = 0;
  xctx->simdata = NULL;
  xctx->simdata_ninst = 0;
  xctx->prep_hash_inst = 0;
  xctx->prep_hash_object = 0;
  xctx->prep_hash_wires = 0;
  xctx->modified = 0;
  xctx->semaphore = 0;
  xctx->paste_from = 0;
  xctx->current_name[0] = '\0';
  xctx->sch_to_compare[0] = '\0';
  xctx->tok_size = 0;
  xctx->netlist_count = 0;
  xctx->netlist_name[0] = '\0';
  xctx->plotfile[0] = '\0';
  xctx->netlist_unconn_cnt = 0; /* unique count of unconnected pins while netlisting */
  xctx->current_dirname[0] = '\0';
  for(i = 0; i < NBOXES; ++i) {
    for(j = 0; j < NBOXES; ++j) {
      xctx->instpin_spatial_table[i][j] = NULL;
      xctx->wire_spatial_table[i][j] = NULL;
      xctx->inst_spatial_table[i][j] = NULL;
      xctx->object_spatial_table[i][j] = NULL;
    }
  }
  xctx->n_hash_objects = 0;
  xctx->node_table = my_calloc(_ALLOC_ID_,  HASHSIZE, sizeof(Node_hashentry *));
  xctx->inst_name_table.table = NULL;
  xctx->inst_name_table.size = 0;
  xctx->floater_inst_table.table = NULL;
  xctx->floater_inst_table.size = 0;
  xctx->hilight_table = my_calloc(_ALLOC_ID_,  HASHSIZE, sizeof(Hilight_hashentry *));

  xctx->window = xctx->save_pixmap = 0;
  xctx->xrect[0].width = xctx->xrect[0].height = xctx->xrect[0].x = xctx->xrect[0].y = 0;
#if HAS_CAIRO==1
  xctx->cairo_ctx = xctx->cairo_save_ctx = NULL;
  xctx->cairo_sfc = xctx->cairo_save_sfc = NULL;
#endif
  xctx->gctiled = 0;
  /* get_unnamed_node() */
  xctx->new_node = 0;
  xctx->node_mult = NULL;
  xctx->node_mult_size = 0;
  /* move.c */
  xctx->rx1 = xctx->rx2 = xctx->ry1 = xctx->ry2 = 0.0;
  xctx->move_rot = 0;
  xctx->move_flip = 0;
  xctx->manhattan_lines = 0;
  xctx->kissing = 0;
  xctx->connect_by_kissing = 0;
  xctx->x1 = xctx->y1 = xctx->x2 = xctx->y2 = xctx->deltax = xctx->deltay = 0.0;
  xctx->movelastsel = 0;
  xctx->rotatelocal=0;
  /* new_wire */
  xctx->nl_x1 = xctx->nl_y1 = xctx->nl_x2 = xctx->nl_y2 = 0.0;
  xctx->nl_xx1 = xctx->nl_yy1 = xctx->nl_xx2 = xctx->nl_yy2 = 0.0;
  /* new_arc */
  xctx->nl_x = xctx->nl_y = xctx->nl_r = xctx->nl_a = xctx->nl_b = xctx->nl_x3 = xctx->nl_y3 = 0.0;
  xctx->nl_state = 0;
  xctx->nl_sweep_angle = 0.0;
  /* new_polygon */
  xctx->nl_polyx = xctx->nl_polyy = NULL;
  xctx->nl_points = xctx->nl_maxpoints = 0;
  /* select_rect */
  xctx->nl_xr = xctx->nl_yr = xctx->nl_xr2 = xctx->nl_yr2 = 0.0;
  xctx->nl_sel = xctx->nl_sem = xctx->nl_dir = 0;

  xctx->hilight_time = 0; /* timestamp for sims */
  xctx->shape_point_selected = 0;
  xctx->drag_elements = 0;
  xctx->hilight_nets = 0;
  xctx->hilight_color = 0;
  for(i=0;i<CADMAXHIER; ++i) {
    xctx->sch[i] = NULL;
    xctx->sch_path[i]=NULL;
    xctx->sch_path_hash[i]=0;
    xctx->sch_inst_number[i]=0;
    xctx->previous_instance[i]=0;
    xctx->hier_attr[i].prop_ptr = NULL;
    xctx->hier_attr[i].templ = NULL;
    xctx->hier_attr[i].sym_extra = NULL;
    xctx->hier_attr[i].symname = NULL;
    xctx->hier_attr[i].fd = NULL;
    xctx->portmap[i].table = NULL;
    xctx->portmap[i].size = 0;
  }
  my_strdup(_ALLOC_ID_, &xctx->sch_path[0],".");

  xctx->sch_inst_number[0] = 1;
  xctx->maxt=CADMAXTEXT;
  xctx->maxw=CADMAXWIRES;
  xctx->maxi=ELEMINST;
  xctx->maxs=ELEMDEF;
  xctx->text=my_calloc(_ALLOC_ID_, xctx->maxt,sizeof(xText));
  xctx->wire=my_calloc(_ALLOC_ID_, xctx->maxw,sizeof(xWire));
  xctx->inst=my_calloc(_ALLOC_ID_, xctx->maxi , sizeof(xInstance) );
  xctx->sym=my_calloc(_ALLOC_ID_, xctx->maxs , sizeof(xSymbol) );
  xctx->maxr=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  xctx->maxa=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  xctx->maxp=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  xctx->maxl=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  for(i=0;i<cadlayers; ++i)
  {
    xctx->maxr[i]=CADMAXOBJECTS;
    xctx->maxp[i]=CADMAXOBJECTS;
    xctx->maxl[i]=CADMAXOBJECTS;
    xctx->maxa[i]=CADMAXOBJECTS;
  }
  xctx->rect=my_calloc(_ALLOC_ID_, cadlayers, sizeof(xRect *));
  xctx->line=my_calloc(_ALLOC_ID_, cadlayers, sizeof(xLine *));
  xctx->poly=my_calloc(_ALLOC_ID_, cadlayers, sizeof(xPoly *));
  xctx->arc=my_calloc(_ALLOC_ID_, cadlayers, sizeof(xArc *));
  for(i=0;i<cadlayers; ++i)
  {
    xctx->rect[i]=my_calloc(_ALLOC_ID_, xctx->maxr[i],sizeof(xRect));
    xctx->arc[i]=my_calloc(_ALLOC_ID_, xctx->maxa[i],sizeof(xArc));
    xctx->poly[i]=my_calloc(_ALLOC_ID_, xctx->maxp[i],sizeof(xPoly));
    xctx->line[i]=my_calloc(_ALLOC_ID_, xctx->maxl[i],sizeof(xLine));
  }
  xctx->rects=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  xctx->polygons=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  xctx->arcs=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  xctx->lines=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  xctx->maxsel=MAXGROUP;
  xctx->sel_array=my_calloc(_ALLOC_ID_, xctx->maxsel, sizeof(Selected));
  xctx->first_sel.n = -1;
  xctx->first_sel.type = 0;
  xctx->first_sel.col = 0;
  xctx->biggridpoint=(XSegment*)my_calloc(_ALLOC_ID_, CADMAXGRIDPOINTS,sizeof(XSegment));
  xctx->gridpoint=(XPoint*)my_calloc(_ALLOC_ID_, CADMAXGRIDPOINTS,sizeof(XPoint));
  xctx->enable_drill = 0;
  xctx->prev_set_modify = -1;
  xctx->prev_crossx = xctx->prev_crossy = 0.0;
  xctx->prev_m_crossx = xctx->prev_m_crossy = 0.0;
  xctx->prev_rubberx = xctx->prev_rubbery = 0.0;
  xctx->prev_gridx = xctx->prev_gridy = 0.0;
  xctx->prev_snapx = xctx->prev_snapy = 0.0;
  xctx->closest_pin_found = 0;
  xctx->mouse_inside = 0;
  xctx->pending_fullzoom = 0;
  my_strncpy(xctx->hiersep, ".", S(xctx->hiersep));
  xctx->no_undo = 0;
  xctx->draw_single_layer = -1;
  xctx->draw_dots = 1;
  xctx->only_probes = 0;
  xctx->menu_removed = 0; /* fullscreen previous setting */
  xctx->save_lw = 0.0;  /* used to save linewidth when selecting 'only_probes' view */
  xctx->already_selected = 0;
  xctx->onetime = 0; /* callback() static var */
  xctx->mouse_moved = 0; /* set to 0 on button1 press, set o 1 on mouse move */
  xctx->max_globals = 0;
  xctx->size_globals = 0;
  xctx->globals = NULL;
  xctx->global_type = NULL;
  xctx->save_netlist_type = 0;
  xctx->some_nets_added = 0;
  xctx->loaded_symbol = 0;
  xctx->no_draw = 0;
  xctx->bbox_set = 0; /* bbox */
  xctx->old_prop = NULL;
  xctx->edit_sym_i = -1;
  xctx->netlist_commands = 0;
  xctx->draw_pixmap = 1;
  xctx->gc=my_calloc(_ALLOC_ID_, cadlayers, sizeof(GC));
  xctx->gcstipple=my_calloc(_ALLOC_ID_, cadlayers, sizeof(GC));
  xctx->color_array=my_calloc(_ALLOC_ID_, cadlayers, sizeof(char*));
  xctx->enable_layer=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  xctx->crosshair_layer = TEXTLAYER;
  xctx->n_active_layers = 0;
  xctx->active_layer=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  xctx->hide_symbols = 0;
  xctx->netlist_type = CAD_SPICE_NETLIST;
  xctx->format = NULL; /* format string for netlist, (copied from custom_format) otherwise use
                        * "format", "verilog_format", "vhdl_format", "tedax_format" */
  /* user specified format string to use for spice netlist (xschem set format command) */
  xctx->custom_format = NULL;
  xctx->top_path = NULL;
  xctx->current_win_path = NULL;
  my_strdup2(_ALLOC_ID_, &xctx->top_path, top_path);
  my_strdup2(_ALLOC_ID_, &xctx->current_win_path, win_path);
  xctx->fill_type=my_calloc(_ALLOC_ID_, cadlayers, sizeof(int));
  xctx->case_insensitive = 0;
  xctx->show_hidden_texts = 0;
  xctx->x_strcmp = strcmp;
  xctx->fill_pattern = 1;
  xctx->draw_window = 0;
  xctx->change_lw = 1;
  xctx->do_copy_area = 1;
  xctx->time_last_modify = -1; /* undefined */
  xctx->warn_disk_file_modified = 1; /* if 1 warn user if underlying file has been changed */
}

void delete_schematic_data(int delete_pixmap)
{
  dbg(1, ("delete_schematic_data: %p %s\n", xctx, xctx->current_name));

  /* assuming this is not needed as we are deleting everything */
  /* unselect_all(0); */

  /* clear static data in get_tok_value() must be done after unselect_all(1)
   * as this functions re-uses get_tok_value() */

  parse_cmd_string(NULL, NULL); /* clear static data in function */
  get_tok_value(NULL, NULL, 0); /* clear static data in function */
  /* delete inst and wire node fields, delete inst_pin spatial hash, and node hash table */
  delete_netlist_structs();
  clear_all_hilights();      /* data structs for hilighting nets/instances */
  get_unnamed_node(0, 0, 0); /* net### enumerator used for netlisting */
  clear_drawing();
  if(delete_pixmap) {
    resetwin(0, 1, 1, 0, 0);  /* delete preview pixmap, delete cairo surfaces */
    if(has_x) free_gc();
  }
  remove_symbols();
  str_replace(NULL, NULL, NULL, 0, -1);
  escape_chars(NULL, "");
  sanitize(NULL);
  is_generator(NULL);
  extra_rawfile(3, NULL, NULL, -1.0, -1.0);
  /* free_rawfile(&xctx->raw, 0); */
  statusmsg("", 1); /* clear allocated string */
  record_global_node(2, NULL, NULL); /* delete global node array */
  free_xschem_data(); /* delete the xctx struct */
}


Xschem_ctx *check_loaded(Xschem_ctx *ctx, const char *sch_name)
{
  int i;
  Xschem_ctx *found = NULL;
  Ptr_hashentry *entry;

  if(!sch_name) return NULL;
  if(ctx && !strcmp(sch_name, ctx->current_name)) {
    found = ctx;
  }
  if(!found) for(i = 0; i < MAX_NEW_WINDOWS; ++i) {
    if(save_xctx[i] && !strcmp(sch_name, save_xctx[i]->current_name)) {
      found = save_xctx[i];
      break;
    } 
  }
  if(!found && (entry = ptr_hash_lookup(&fork_table, sch_name, NULL, XLOOKUP))) found = entry->value;
  return found;
}

void set_unique_sch_name(Xschem_ctx *ctx, const char *name)
{       
  int i; 
  struct stat buf;
  char schname[PATH_MAX];
  char basename[PATH_MAX];
  const char *present_dir = getenv("PWD") ? getenv("PWD") : pwd_dir;

  my_strncpy(basename, get_cell(name, 0), S(basename));
  if(strstr(basename, "untitled") == basename) {
    const char *tmp;
    if((tmp = strstr(name, ".sym")) && tmp[4] == '\0') ctx->netlist_type = CAD_SYMBOL_ATTRS;
    else ctx->netlist_type = CAD_SPICE_NETLIST;
    set_tcl_netlist_type(ctx); 
  }
  for(i=0;; ++i) {
    if(i == 0) my_snprintf(schname, S(schname), "%s.sch", basename);
    else my_snprintf(schname, S(schname), "%s-%d.sch", basename, i);
    if(stat(schname, &buf) && !check_loaded(ctx, schname)) break;
  }  
  my_free(_ALLOC_ID_, &ctx->sch[ctx->currsch]);
  my_mstrcat(_ALLOC_ID_, &ctx->sch[ctx->currsch], present_dir, "/", schname, NULL);
  my_strncpy(ctx->current_name, schname, S(ctx->current_name));
  my_strncpy(ctx->current_dirname, present_dir, S(ctx->current_dirname));
}

int compare_schematics(const char *f)
{
  Int_hashtable table1 = {NULL, 0},  table2 = {NULL, 0};
  Int_hashentry *found;
  char *s = NULL;
  int i;
  size_t l;
  int ret=0; /* ret==0 means no differences found */
  Xschem_ctx *save_xctx;

  int_hash_init(&table1, HASHSIZE);
  int_hash_init(&table2, HASHSIZE);

  dbg(1, ("compare_schematics(): xctx->sch_to_compare=%s\n", xctx->sch_to_compare));
  /* set filename of schematic to compare */
  if(f == NULL) {
    tcleval("load_file_dialog {Schematic to compare with} *.\\{sch,sym,tcl\\} INITIALLOADDIR");
    if(tclresult()[0]) my_strncpy(xctx->sch_to_compare, tclresult(), S(xctx->sch_to_compare));
    else my_strncpy(xctx->sch_to_compare, "", S(xctx->sch_to_compare));
  } else if(f[0] != '\0') {
    my_strncpy(xctx->sch_to_compare, f, S(xctx->sch_to_compare));
  }
  if(!xctx->sch_to_compare[0]) {
     my_strncpy(xctx->sch_to_compare, xctx->sch[xctx->currsch], S(xctx->sch_to_compare));
     info("Compare current schematic with saved version of itself!\n");
  }

  /* HASH SCHEMATIC 1 */
  for(i = 0; i < xctx->instances; ++i) {
    l =  1024 + strlen(xctx->inst[i].prop_ptr ? xctx->inst[i].prop_ptr : "");
    my_realloc(_ALLOC_ID_, &s, l);
    my_snprintf(s, l, "C %s %g %g %d %d %s",  tcl_hook2(xctx->inst[i].name),
        xctx->inst[i].x0, xctx->inst[i].y0, xctx->inst[i].rot, xctx->inst[i].flip,
        xctx->inst[i].prop_ptr ?  xctx->inst[i].prop_ptr : "");
    int_hash_lookup(&table1, s, i, XINSERT_NOREPLACE);
  }
  for(i=0;i<xctx->wires; ++i)
  {
    l =1024 + strlen(xctx->wire[i].prop_ptr ? xctx->wire[i].prop_ptr : "");
    my_realloc(_ALLOC_ID_, &s, l);
    my_snprintf(s, l, "N %g %g %g %g", xctx->wire[i].x1,  xctx->wire[i].y1,
        xctx->wire[i].x2, xctx->wire[i].y2);
    int_hash_lookup(&table1, s, i, XINSERT_NOREPLACE);
  }


  /* save old xctx and create new xctx for compare schematic */
  save_xctx = xctx;
  xctx = NULL;
  alloc_xschem_data("", ".drw");
  xctx->netlist_type = CAD_SPICE_NETLIST;
  tclsetvar("netlist_type","spice");
  init_pixdata(); /* populate xctx->fill_type array that is used in create_gc() to set fill styles */
  /* draw in same window */
  xctx->window = save_xctx->window;
  /* copy filename from saved schematic ctx */
  my_strncpy(xctx->sch_to_compare, save_xctx->sch_to_compare, S(xctx->sch_to_compare));
  set_snap(0); /* set default value specified in xschemrc as 'snap' else CADSNAP */
  set_grid(0); /* set default value specified in xschemrc as 'grid' else CADGRID */
  create_gc();
  enable_layers();
  build_colors(0.0, 0.0);

  /* copy graphic context data from schematic 1 */
  xctx->areax1 = save_xctx->areax1;
  xctx->areax2 = save_xctx->areax2;
  xctx->areay1 = save_xctx->areay1;
  xctx->areay2 = save_xctx->areay2;
  xctx->areaw = save_xctx->areaw;
  xctx->areah = save_xctx->areah;
  xctx->xrect[0].x = save_xctx->xrect[0].x;
  xctx->xrect[0].y = save_xctx->xrect[0].y;
  xctx->xrect[0].width = save_xctx->xrect[0].width;
  xctx->xrect[0].height = save_xctx->xrect[0].height;
  xctx->save_pixmap = save_xctx->save_pixmap;
  xctx->gctiled = save_xctx->gctiled;
#if HAS_CAIRO==1
  xctx->cairo_ctx = save_xctx->cairo_ctx;
  xctx->cairo_save_ctx = save_xctx->cairo_save_ctx;
#endif

  /* set identical viewport */
  xctx->zoom = save_xctx->zoom;
  xctx->mooz = save_xctx->mooz;
  xctx->xorigin = save_xctx->xorigin;
  xctx->yorigin = save_xctx->yorigin;
  /* Load schematic 2 for comparing */
  load_schematic(1, xctx->sch_to_compare, 0x1e, 1); /* last param to 0, do not alter window title */

  /* HASH SCHEMATIC 2 , CHECK SCHEMATIC 2 WITH SCHEMATIC 1 */
  for(i = 0; i < xctx->instances; ++i) {
    l =  1024 + strlen(xctx->inst[i].prop_ptr ? xctx->inst[i].prop_ptr : "");
    my_realloc(_ALLOC_ID_, &s, l);
    my_snprintf(s, l, "C %s %g %g %d %d %s",  tcl_hook2(xctx->inst[i].name),
        xctx->inst[i].x0, xctx->inst[i].y0, xctx->inst[i].rot, xctx->inst[i].flip,
        xctx->inst[i].prop_ptr ?  xctx->inst[i].prop_ptr : "");
    int_hash_lookup(&table2, s, i, XINSERT_NOREPLACE);
    found = int_hash_lookup(&table1, s, i, XLOOKUP);
    if(!found) {
      dbg(1, ("schematic 2 instance %d: %s mismatch or not found in schematic 1\n", i,
         xctx->inst[i].instname ? xctx->inst[i].instname : ""));
      xctx->inst[i].sel = SELECTED;
      set_first_sel(ELEMENT, i, 0);
      xctx->need_reb_sel_arr=1;
      ret = 1;
    }
  }
  for(i=0;i<xctx->wires; ++i)
  {
    l =1024 + strlen(xctx->wire[i].prop_ptr ? xctx->wire[i].prop_ptr : "");
    my_realloc(_ALLOC_ID_, &s, l);
    my_snprintf(s, l, "N %g %g %g %g", xctx->wire[i].x1,  xctx->wire[i].y1,
        xctx->wire[i].x2, xctx->wire[i].y2);
    int_hash_lookup(&table2, s, i, XINSERT_NOREPLACE);
    found = int_hash_lookup(&table1, s, i, XLOOKUP);
    if(!found) {
      dbg(1, ("schematic 2 net %d: %s mismatch or not found in schematic 1\n", i,
         xctx->wire[i].prop_ptr ? xctx->wire[i].prop_ptr : ""));
      xctx->wire[i].sel = SELECTED;
      set_first_sel(WIRE, i, 0);
      xctx->need_reb_sel_arr=1;
      ret = 1;
    }
  }
  /* draw mismatches in red */
  if(ret) {
    rebuild_selected_array();
    draw_selection(xctx->gc[PINLAYER], 0);
  }
  unselect_all(0);

  /* delete compare schematic data */
  delete_schematic_data(0); /* do not delete save_pixmap */

  /* restore schematic 1 */
  xctx = save_xctx;

  /* CHECK SCHEMATIC 1 WITH SCHEMATIC 2*/
  for(i = 0; i < xctx->instances; ++i) {
    l = 1024 + strlen(xctx->inst[i].prop_ptr ? xctx->inst[i].prop_ptr : "");
    my_realloc(_ALLOC_ID_,&s, l);
    my_snprintf(s, l, "C %s %g %g %d %d %s",  tcl_hook2(xctx->inst[i].name),
        xctx->inst[i].x0, xctx->inst[i].y0, xctx->inst[i].rot, xctx->inst[i].flip,
        xctx->inst[i].prop_ptr ?  xctx->inst[i].prop_ptr : "");
    found = int_hash_lookup(&table2, s, i, XLOOKUP);
    if(!found) {
      xctx->inst[i].sel = SELECTED;
      set_first_sel(ELEMENT, i, 0);
      xctx->need_reb_sel_arr=1;
      ret = 1;
    }
  }
  for(i=0;i<xctx->wires; ++i)
  {
    l = 1024 + strlen(xctx->wire[i].prop_ptr ? xctx->wire[i].prop_ptr : "");
    my_realloc(_ALLOC_ID_, &s, l);
    my_snprintf(s, l, "N %g %g %g %g", xctx->wire[i].x1,  xctx->wire[i].y1,
        xctx->wire[i].x2, xctx->wire[i].y2);
    found = int_hash_lookup(&table2, s, i, XLOOKUP);
    if(!found) {
      xctx->wire[i].sel = SELECTED;
      xctx->need_reb_sel_arr=1;
      ret = 1;
    }
  }
  int_hash_free(&table1);
  int_hash_free(&table2);
  rebuild_selected_array();
  draw_selection(xctx->gc[SELLAYER], 0);
  my_free(_ALLOC_ID_, &s);
  return ret;
}


static void xwin_exit(void)
{
 int i;
 if(!init_done) {
   info("xwin_exit() double call, doing nothing...\n");
   return;
 }
 dbg(1, ("xwin_exit(): clearing drawing data structures\n"));

 if(has_x) tcleval("store_geom . [xschem get current_name]");
 fork_sch(4, NULL, 0, 1);
 if(xctx->infowindow_text) my_free(_ALLOC_ID_, &xctx->infowindow_text);
 if(has_x) new_schematic("destroy_all", "1", NULL, 1);
 drawbezier(xctx->window, xctx->gc[0], 0, NULL, NULL, 0, 0);

 if(tclgetboolvar("preserve_undo")) {
   save_undo_table(NULL, NULL, XDELETE_ALL);
 }

 delete_schematic_data(1);
 if(has_x) {
   Tk_DestroyWindow(mainwindow);
   #ifdef __unix__
   if(cad_icon_pixmap) {
     XFreePixmap(display, cad_icon_pixmap);
     XFreePixmap(display, cad_icon_mask);
   }
   #else
   if (cad_icon_pixmap) Tk_FreePixmap(display, cad_icon_pixmap);
   #endif
   #ifdef __unix__
   for(i = 0; i < cadlayers; ++i) XFreePixmap(display,pixmap[i]);
   #else
   for(i = 0; i < cadlayers; ++i) Tk_FreePixmap(display, pixmap[i]);
   #endif
   my_free(_ALLOC_ID_, &pixmap);
 }

 /* global context - graphic preferences/settings */
 for(i=0;i<cadlayers; ++i) {
   my_free(_ALLOC_ID_, &pixdata[i]);
 }
 my_free(_ALLOC_ID_, &pixdata);
 my_free(_ALLOC_ID_, &cli_opt_tcl_command);
 my_free(_ALLOC_ID_, &cli_opt_preinit_command);
 my_free(_ALLOC_ID_, &cli_opt_tcl_post_command);
 clear_expandlabel_data();
 get_sym_template(NULL, NULL); /* clear static data in function */
 list_tokens(NULL, 0); /* clear static data in function */
 translate(-1, NULL, NULL); /* clear static data in function */
 subst_token(NULL, NULL, NULL); /* clear static data in function */
 find_nth(NULL, "", "", 0, 0); /* clear static data in function */
 trim_chars(NULL, ""); /* clear static data in function */
 tcl_hook2(NULL); /* clear static data in function */
 spice_get_node(NULL); /* clear static data in function */
 save_ascii_string(NULL, NULL, 0); /* clear static data in function */
 eval_expr_clear_table(); /* clear expression parser data */

 dbg(1, ("xwin_exit(): removing font\n"));
 for(i=0;i<127; ++i) my_free(_ALLOC_ID_, &character[i]);
 dbg(1, ("xwin_exit(): closed display\n"));
 my_strncpy(cli_opt_filename, "", S(cli_opt_filename));
 my_free(_ALLOC_ID_, &old_win_path);
 my_free(_ALLOC_ID_, &xschem_executable);
 dbg(1, ("xwin_exit(): deleted undo buffer\n"));
 /* delete cmdline stuff */
 for(i = 0 ; i < cli_opt_argc; ++i) {
   my_free(_ALLOC_ID_, &cli_opt_argv[i]);
 }
 my_free(_ALLOC_ID_, &cli_opt_argv);
 if(xschem_web_dirname[0]) tclvareval("file delete -force ", xschem_web_dirname, NULL);
 if(errfp!=stderr) fclose(errfp);
 errfp=stderr;
 dbg(1, ("xwin_exit(): closing tcp servers\n"));
 tcleval("if {[info exists xschem_server_getdata(server)]} { close $xschem_server_getdata(server) }");
 tcleval("if {[info exists bespice_server_getdata(server)]} { close $bespice_server_getdata(server) }");
 if(!cli_opt_detach) printf("\n");
 #if HAS_CAIRO==1
 cairo_debug_reset_static_data();  /* so valgrind does not report leaked data I can not control */
 #endif
 init_done=0; /* 20150409 to avoid multiple calls */
}


/*
 *  color structures in xschem:
 *  - char *xctx->color_array[]:
 *      array of color character  names ("#xxxxxx" hex) indexed by xschem layer number.
 *      these are set from tcl 'color' list variable in init_color_array()
 *  - unsigned int xctx->color_index[]:
 *      array of integers, pixel values, color lookup table, indexed by xschem layer num.
 *      this array is initialized in build_colors() by calling find_best_color()
 *      indexes are returned from XAllocNamedColor()
 *      these are used in XSetForeground and XSetBackground calls:
 *        XSetForeground(display, gc, xctx->color_index[i])
 *  - XColor xctx->xcolor_array[]:
 *      array of 256 XColor structures:
 *      typedef struct {
 *        unsigned long pixel; //  pixel value
 *        unsigned short red, green, blue; // rgb values
 *        char flags; // DoRed, DoGreen, DoBlue 	
 *        char pad;
 *      } XColor;
 *      This array is used temporarily in find_best_color() to store all
 *      allocated colors in case of pseudocolor visuals to find best substitute when
 *      XAllocNamedColor fails to find the requested "color_array[i]".
 *      When all xctx->color_index[] are populated with pixel values xctx->xcolor_array[]
 *      is reset with the xschem layer colors in build_colors() using XLookupColor():
 *        for(i=0;i<cadlayers; ++i) {
 *          XLookupColor(display, colormap, xctx->color_array[i], &xcolor_exact, &xcolor);
 *          xctx->xcolor_array[i] = xcolor;
 *        }
 *
 *
 *
 */
int build_colors(double dim, double dim_bg)
{
    int i;
    dbg(1, ("build_colors(): dim=%g, dim_bg=%g\n", dim, dim_bg));
    if(tclgetboolvar("dark_colorscheme")) {
      tcleval("llength $dark_colors");
      if(atoi(tclresult())>=cadlayers){
        tcleval("set tctx::colors $dark_colors");
      }
    } else {
      tcleval("llength $light_colors");
      if(atoi(tclresult()) >=cadlayers){
        tcleval("set tctx::colors $light_colors");
      }
    }
    tcleval("llength $tctx::colors");
    if(atoi(tclresult())<cadlayers){
      info("Tcl var tctx::colors not set correctly\n");
      return -1; /* fail */
    } else {
      tcleval("regsub -all {\"} $tctx::colors {} svg_colors");
      tcleval("regsub -all {#} $svg_colors {0x} svg_colors");
    }
    init_color_array(dim, dim_bg);
    if(has_x) for(i=0;i<cadlayers; ++i)
    {
     xctx->color_index[i] = find_best_color(xctx->color_array[i]);
    }
    if(has_x) for(i=0;i<cadlayers; ++i)
    {
      XSetBackground(display, xctx->gc[i], xctx->color_index[0]); /* for dashed lines 'off' color */
      XSetForeground(display, xctx->gc[i], xctx->color_index[i]);
      XSetForeground(display, xctx->gcstipple[i], xctx->color_index[i]);
    }
    if(has_x) for(i=0;i<cadlayers; ++i) {
#ifdef __unix__
      XLookupColor(display, colormap, xctx->color_array[i], &xcolor_exact, &xcolor);
      xctx->xcolor_array[i] = xcolor;
#else
      Tk_Window mainwindow = Tk_MainWindow(interp);
      XColor *xc = Tk_GetColor(interp, mainwindow, xctx->color_array[i]);
      xctx->xcolor_array[i] = *xc;
#endif
    }
    if(has_x) tcleval("reconfigure_layers_menu");
    return 0; /* success */
}

void set_clip_mask(int what)
{
  int i;
  if(what == SET) {
    for(i=0;i<cadlayers; ++i)
    {
      #if 1 /* set to 0 to emulate Windows that does not have this function */
      XSetClipRectangles(display, xctx->gc[i], 0,0, xctx->xrect, 1, Unsorted);
      XSetClipRectangles(display, xctx->gcstipple[i], 0,0, xctx->xrect, 1, Unsorted);
      #endif
    }
    #if 1 /* set to 0 to emulate Windows that does not have this function */
    XSetClipRectangles(display, xctx->gctiled, 0,0, xctx->xrect, 1, Unsorted);
    #endif
    #if HAS_CAIRO==1
    cairo_rectangle(xctx->cairo_ctx, xctx->xrect[0].x, xctx->xrect[0].y,
                    xctx->xrect[0].width, xctx->xrect[0].height);
    cairo_clip(xctx->cairo_ctx);
    cairo_rectangle(xctx->cairo_save_ctx, xctx->xrect[0].x, xctx->xrect[0].y,
                    xctx->xrect[0].width, xctx->xrect[0].height);
    cairo_clip(xctx->cairo_save_ctx);
    #endif
  } else if(what == END) {
    for(i=0;i<cadlayers; ++i)
    {
     XSetClipMask(display, xctx->gc[i], None);
     XSetClipMask(display, xctx->gcstipple[i], None);
    }
    XSetClipMask(display, xctx->gctiled, None);
    #if HAS_CAIRO==1
    cairo_reset_clip(xctx->cairo_ctx);
    cairo_reset_clip(xctx->cairo_save_ctx);
    #endif
  }
}
#ifdef __unix__
/* moved here to avoid Xorg-specific calls in move.c */
int pending_events(void)
{
  return XPending(display);
}
#endif

/* topwin: .drw (always in tabbed interface) or .x1.drw, .x2.drw ... for multiple windows */
void toggle_fullscreen(const char *topwin)
{
  char fullscr[]="add,fullscreen";
  char normal[]="remove,fullscreen";
  unsigned int topwin_id;
  Window rootwindow, parent_id;
  Window *framewin_child_ptr=NULL;
  unsigned int framewindow_nchildren;
  int fs;
  char *toplevel = (xctx->top_path[0] ? xctx->top_path : ".");

  dbg(1, ("toggle_fullscreen(): topwin=%s\n", topwin));
  if(!strcmp(topwin, ".drw")) {
    tcleval( "winfo id .");
    sscanf(tclresult(), "0x%x", (unsigned int *) &topwin_id);
  } else {
    /* xctx->top_path is empty string for main window or .x1, .x2, ... for additional windows */
    tclvareval("winfo id ", xctx->top_path, NULL);
    sscanf(tclresult(), "0x%x", (unsigned int *) &topwin_id);
  }
  XQueryTree(display, topwin_id, &rootwindow, &parent_id, &framewin_child_ptr, &framewindow_nchildren);
  fs = tclgetintvar("fullscreen");
  fs = (fs+1)%3;
  if(fs==1) tclsetvar("fullscreen","1");  /* full screen with menubar, toolbar, tabs, statusbar */
  else if(fs==2) tclsetvar("fullscreen","2"); /* full screen with only drawing area */
  else tclsetvar("fullscreen","0"); /* normal view */

  dbg(1, ("toggle_fullscreen(): fullscreen=%d\n", fs));
  if(fs==2) {
    if(tclgetboolvar("toolbar_visible")) {
      xctx->menu_removed |= 2; /* menu_removed bit 1 == 1: toolbar was removed */
      tclvareval("toolbar_hide ", xctx->top_path, NULL);
    }
    tclvareval("pack forget ", xctx->top_path, ".tabs", NULL);
    tclvareval("pack forget ", xctx->top_path, ".statusbar", NULL);
    tclvareval(toplevel, " configure -menu {}", NULL);
    xctx->menu_removed |= 1; /* menu_removed bit 0 == 1: other bars were removed */
  } else if(xctx->menu_removed) { /* bars were removed so pack them back */
    tclvareval("pack forget ", xctx->top_path, ".drw", NULL);
    tclvareval("pack ", xctx->top_path, ".statusbar  -side bottom -fill x", NULL);
    tclvareval("pack ", xctx->top_path, ".drw  -side right -fill both -expand true", NULL);
    tclvareval(toplevel, " configure -menu .menubar", NULL);
    if(tclgetboolvar("tabbed_interface")) {
      tclvareval("pack_tabs", NULL);
    }
    if(xctx->menu_removed & 2) tclvareval("toolbar_show ", xctx->top_path, NULL);
    xctx->menu_removed=0;
  }
  if(fs == 1) {
    xctx->pending_fullzoom=1;
    window_state(display , parent_id,fullscr); /* full screen with menus and toolbars */
  } else if(fs == 2) {
    xctx->pending_fullzoom=2;
    window_state(display , parent_id,normal); /* full screen, only drawing area */
    window_state(display , parent_id,fullscr);
  } else {
    xctx->pending_fullzoom=1;
    window_state(display , parent_id,normal); /* normal view */
    /* when switching back from fullscreen multiple ConfigureNotify events are generated.
     * pending_fullzoom does not work on the last correct ConfigureNotify event,
     * so we zoom_full() again */
  }
  zoom_full(1, 0, 1 + 2 * tclgetboolvar("zoom_full_center"), 0.97); /* draw */
}


static void tclexit(ClientData s)
{
  dbg(1, ("tclexit() INVOKED\n"));
  if(init_done) xwin_exit();
}

static int source_tcl_file(char *s)
{
  char *tmp = NULL;
  char lineno[30];
  if(Tcl_EvalFile(interp, s)==TCL_ERROR) {

    my_strncpy(lineno,  my_itoa(Tcl_GetErrorLine(interp)), S(lineno));
    info("Tcl_AppInit() error: can not execute %s, please fix:\n", s);
    info("%s", tclresult());
    #if TCL_MAJOR_VERSION >= 8 && TCL_MINOR_VERSION >=6
    info("\nLine No: %d\n", Tcl_GetErrorLine(interp));
    #endif
    info("\n");
    #if TCL_MAJOR_VERSION >= 8 && TCL_MINOR_VERSION >=6
    my_mstrcat(_ALLOC_ID_, &tmp, 
      "tk_messageBox -icon error -type ok -message {Tcl_AppInit() err 1: can not execute ",
       s, ", please fix:\n", tclresult(), "\nLine No: ", lineno, "\n}", NULL);
    #else
    my_mstrcat(_ALLOC_ID_, &tmp, 
      "tk_messageBox -icon error -type ok -message {Tcl_AppInit() err 1: can not execute ",
       s, ", please fix:\n", tclresult(), "\n}", NULL);
    #endif
    if(has_x) {
      tcleval( "wm withdraw .");
      tcleval( tmp);
      my_free(_ALLOC_ID_, &tmp);
      Tcl_Exit(EXIT_FAILURE);
    } else {
      if(tmp) my_free(_ALLOC_ID_, &tmp);
      Tcl_Exit(EXIT_FAILURE);
    }
    /* should never come here... */
    return TCL_ERROR;
  }
  return TCL_OK;
}

static void inherit_graphic_context(Xschem_ctx *new, Xschem_ctx *old)
{ 
  int c;
        
  new->window = old->window;
  new->gctiled = old->gctiled;
  new->save_pixmap = old->save_pixmap;
  new->lw = old->lw;
  new->min_lw = old->min_lw;
  #if HAS_CAIRO==1
  new->cairo_ctx = old->cairo_ctx;
  new->cairo_save_ctx = old->cairo_save_ctx;
  new->cairo_sfc = old->cairo_sfc;
  new->cairo_save_sfc = old->cairo_save_sfc;
  #endif
      
  new->areax1 = old->areax1;
  new->areax2 = old->areax2;
  new->areay1 = old->areay1;
  new->areay2 = old->areay2;
  new->areaw = old->areaw;
  new->areah = old->areah;
  new->xrect[0] = old->xrect[0];

  for(c = 0; c < cadlayers; ++c) {
    new->gc[c] = old->gc[c];
    new->gcstipple[c] = old->gcstipple[c];
    my_strdup2(_ALLOC_ID_, &new->color_array[c], old->color_array[c]);
    new->enable_layer[c] = old->enable_layer[c];
    new->active_layer[c] = old->active_layer[c];
    new->fill_type[c] = old->fill_type[c];
  }   
}

/* flags: 
 *   2: copy only metadata, not schematic data(yields an empty schematic)
 *   8: do not uniquify name
 *  16: copy undo pointers and undo directory
 */
void sch_deep_copy(Xschem_ctx *dest, Xschem_ctx *source, const char *sch_name, int flags)
{
  int i, c;
  /* Xschem_ctx *save_xctx = xctx; */

  /* METADATA */
  inherit_graphic_context(dest, source);

  dest->n_active_layers = source->n_active_layers;
  
  dest->netlist_type = source->netlist_type;
  dest->netlist_count = source->netlist_count;
  dest->crosshair_layer = source->crosshair_layer;
  my_strdup2(_ALLOC_ID_, &dest->format, source->format);
  my_strdup2(_ALLOC_ID_, &dest->custom_format, source->custom_format);

  dest->xorigin = source->xorigin;
  dest->yorigin = source->yorigin;
  dest->zoom = source->zoom;
  dest->mooz = source->mooz;
  dest->ui_state = source->ui_state;
  dest->ui_state2 = source->ui_state2;
  dest->constr_mv = source->constr_mv;
  dest->mousex = source->mousex;
  dest->mousey = source->mousey;
  dest->mousex_snap = source->mousex_snap;
  dest->mousey_snap = source->mousey_snap;
  dest->mx_double_save = source->mx_double_save;
  dest->my_double_save = source->my_double_save;
  dest->intuitive_interface = source->intuitive_interface;

  dest->hilight_color = source->hilight_color;
  dest->hilight_nets = source->hilight_nets;
  dest->rectcolor = source->rectcolor;
  dest->cadhalfdotsize = source->cadhalfdotsize;

  dest->ev_precision = source->ev_precision;
  my_strncpy(dest->hiersep, source->hiersep, S(source->hiersep));

  dest->change_lw = source->change_lw;
  dest->push_undo = source->push_undo;
  dest->pop_undo = source->pop_undo;
  dest->delete_undo = source->delete_undo;
  dest->clear_undo = source->clear_undo;
  dest->show_hidden_texts = source->show_hidden_texts;
  dest->x_strcmp = source->x_strcmp;
  dest->case_insensitive = source->case_insensitive;
  dest->fill_pattern = source->fill_pattern;
  dest->draw_dots = source->draw_dots;
  dest->no_draw = source->no_draw;
  dest->no_undo = source->no_undo;
  dest->menu_removed = source->menu_removed;
  dest->hide_symbols = source->hide_symbols;
  dest->only_probes = source->only_probes;
  dest->draw_single_layer = source->draw_single_layer;
  dest->draw_pixmap = source->draw_pixmap;
  dest->draw_window = source->draw_window;

  memcpy(dest->color_index, source->color_index, sizeof(dest->color_index));
  memcpy(dest->xcolor_array, source->xcolor_array, sizeof(dest->xcolor_array));

  if(flags & 2) { /* copy metadata only */
    return;
  }

  /* SCHEMATIC DATA */
  dest->currsch = source->currsch;

  for(i = 0; i < CADMAXHIER; ++i) {
    my_strdup2(_ALLOC_ID_, &dest->sch[i], source->sch[i]);
    my_strdup2(_ALLOC_ID_, &dest->sch_path[i], source->sch_path[i]);
    dest->sch_path_hash[i] = source->sch_path_hash[i];
    dest->sch_inst_number[i] = source->sch_inst_number[i];
    dest->previous_instance[i] = source->previous_instance[i];
    my_strdup2(_ALLOC_ID_, &dest->hier_attr[i].prop_ptr, source->hier_attr[i].prop_ptr);
    my_strdup2(_ALLOC_ID_, &dest->hier_attr[i].templ, source->hier_attr[i].templ);
    my_strdup2(_ALLOC_ID_, &dest->hier_attr[i].sym_extra, source->hier_attr[i].sym_extra);
    my_strdup2(_ALLOC_ID_, &dest->hier_attr[i].symname, source->hier_attr[i].symname);
    dest->hier_attr[i].x0 = source->hier_attr[i].x0;
    dest->hier_attr[i].y0 = source->hier_attr[i].y0;
    dest->hier_attr[i].rot = source->hier_attr[i].rot;
    dest->hier_attr[i].flip = source->hier_attr[i].flip;
    dest->zoom_array[i] = source->zoom_array[i];
    str_hash_copy(&(dest->portmap[i]), &(source->portmap[i]));
  }
  
  my_strdup2(_ALLOC_ID_, &dest->schvhdlprop      , source->schvhdlprop        );
  my_strdup2(_ALLOC_ID_, &dest->schverilogprop   , source->schverilogprop     );
  my_strdup2(_ALLOC_ID_, &dest->schprop          , source->schprop            );
  my_strdup2(_ALLOC_ID_, &dest->schspectreprop   , source->schspectreprop     );
  my_strdup2(_ALLOC_ID_, &dest->schsymbolprop    , source->schsymbolprop      );
  my_strdup2(_ALLOC_ID_, &dest->schtedaxprop     , source->schtedaxprop       );
  my_strdup2(_ALLOC_ID_, &dest->version_string, source->version_string);
  my_strdup2(_ALLOC_ID_, &dest->header_text, source->header_text);


  my_strncpy(dest->file_version, source->file_version, S(dest->file_version));

  dest->graph_master = source->graph_master;
  dest->graph_cursor1_x = source->graph_cursor1_x;
  dest->graph_cursor2_x = source->graph_cursor2_x;
  dest->graph_flags = source->graph_flags;
  dest->graph_top = source->graph_top;
  dest->graph_bottom = source->graph_bottom;
  dest->graph_left = source->graph_left;
  dest->graph_lastsel = source->graph_lastsel;
  dest->graph_struct.hilight_wave = source->graph_struct.hilight_wave;

  my_strncpy(dest->plotfile, source->plotfile, S(dest->plotfile));
  my_strncpy(dest->netlist_name, source->netlist_name, S(dest->netlist_name));

  my_strncpy(dest->current_dirname, source->current_dirname, S(dest->current_dirname));
  my_strncpy(dest->current_name, source->current_name, S(dest->current_name));

  if(!(flags & 8)) set_unique_sch_name(dest, sch_name);

  /* copy undo data */
  if(flags & 16) {
    dest->cur_undo_ptr = source->cur_undo_ptr;
    dest->saved_cur_undo_ptr = source->saved_cur_undo_ptr;
    dest->head_undo_ptr = source->head_undo_ptr;
    dest->tail_undo_ptr = source->tail_undo_ptr;
    dest->undo_initialized = source->undo_initialized;
    if(xctx->undo_type == 1) {
      mem_copy_undo(dest, source);
    } else {

      if( !my_strdup(_ALLOC_ID_, &dest->undo_dirname,
           create_tmpdir("xschem_undo_", get_cell_w_ext(dest->current_name, 0)) )) {
        info("sch_deep_copy(): problems creating tmp undo dir, Undo will be disabled\n");
        info("sch_deep_copy(): Check permissions in %s\n", tclgetvar("XSCHEM_TMP_DIR"));
        dest->no_undo = 1; /* disable undo */
      } else {
        tclvareval("undo_file_copy {", dest->undo_dirname, "} {", source->undo_dirname, "}", NULL);
      }
    }
  }

  raw_copy(&dest->raw, source->raw, dest);
  extra_raw_arr_copy(dest, source);

  dest->time_last_modify = source->time_last_modify;
  dest->warn_disk_file_modified = source->warn_disk_file_modified;
  dest->undo_type = source->undo_type;
  dest->modified = source->modified;
  dest->prev_set_modify = source->prev_set_modify;
  dest->semaphore = 0; /* better set to 0, if this function call originates from callback() */

  hilight_hash_copy(dest, source);
  node_hash_copy(dest, source);


  for(c = 0; c < cadlayers; ++c) {
    dest->maxl[c] = dest->lines[c] = source->lines[c];
    my_realloc(_ALLOC_ID_, &dest->line[c], dest->lines[c] * sizeof(xLine));
    for(i = 0;i<dest->lines[c]; ++i) {
      dest->line[c][i] = source->line[c][i];
      dest->line[c][i].prop_ptr = NULL;
      my_strdup2(_ALLOC_ID_, &dest->line[c][i].prop_ptr, source->line[c][i].prop_ptr);
    }

    dest->maxr[c] = dest->rects[c] = source->rects[c];
    my_realloc(_ALLOC_ID_, &dest->rect[c], dest->rects[c] * sizeof(xRect));
    for(i = 0;i<dest->rects[c]; ++i) {
      dest->rect[c][i] = source->rect[c][i];
      dest->rect[c][i].prop_ptr = NULL;
      my_strdup2(_ALLOC_ID_, &dest->rect[c][i].prop_ptr, source->rect[c][i].prop_ptr);
      dest->rect[c][i].extraptr = NULL;
    }

    dest->maxa[c] = dest->arcs[c] = source->arcs[c];
    my_realloc(_ALLOC_ID_, &dest->arc[c], dest->arcs[c] * sizeof(xArc));
    for(i = 0;i<dest->arcs[c]; ++i) {
      dest->arc[c][i] = source->arc[c][i];
      dest->arc[c][i].prop_ptr = NULL;
      my_strdup2(_ALLOC_ID_, &dest->arc[c][i].prop_ptr, source->arc[c][i].prop_ptr);
    }

    dest->maxp[c] = dest->polygons[c] = source->polygons[c];
    my_realloc(_ALLOC_ID_, &dest->poly[c], dest->polygons[c] * sizeof(xPoly));
    for(i = 0;i<dest->polygons[c]; ++i) {
      int points = source->poly[c][i].points;
      dest->poly[c][i] = source->poly[c][i];
      dest->poly[c][i].prop_ptr = NULL;
      my_strdup2(_ALLOC_ID_, &dest->poly[c][i].prop_ptr, source->poly[c][i].prop_ptr);
      dest->poly[c][i].x = my_malloc(_ALLOC_ID_, points * sizeof(double));
      dest->poly[c][i].y = my_malloc(_ALLOC_ID_, points * sizeof(double));
      dest->poly[c][i].selected_point = my_malloc(_ALLOC_ID_, points * sizeof(unsigned short));
      memcpy(dest->poly[c][i].x, source->poly[c][i].x, points * sizeof(double));
      memcpy(dest->poly[c][i].y, source->poly[c][i].y, points * sizeof(double));
      memcpy(dest->poly[c][i].selected_point, source->poly[c][i].selected_point,
        points * sizeof(unsigned short));
    }
  }

  dest->maxi = dest->instances = source->instances;
  my_realloc(_ALLOC_ID_, &dest->inst, dest->instances * sizeof(xInstance));
  for(i = 0;i<dest->instances; ++i) {
    dest->inst[i] = source->inst[i];
    dest->inst[i].prop_ptr = NULL;
    dest->inst[i].name = NULL;
    dest->inst[i].instname = NULL;
    dest->inst[i].lab = NULL;
    dest->inst[i].node = NULL;
    my_strdup2(_ALLOC_ID_, &dest->inst[i].prop_ptr, source->inst[i].prop_ptr);
    my_strdup2(_ALLOC_ID_, &dest->inst[i].name, source->inst[i].name);
    my_strdup2(_ALLOC_ID_, &dest->inst[i].instname, source->inst[i].instname);
    my_strdup2(_ALLOC_ID_, &dest->inst[i].lab, source->inst[i].lab);
  }

  dest->maxt = dest->texts = source->texts;
  my_realloc(_ALLOC_ID_, &dest->text, dest->texts * sizeof(xText));
  for(i = 0;i<dest->texts; ++i) {
    dest->text[i] = source->text[i];
    dest->text[i].txt_ptr = NULL;
    dest->text[i].font = NULL;
    dest->text[i].floater_instname = NULL;
    dest->text[i].floater_ptr = NULL;
    dest->text[i].prop_ptr = NULL;
    my_strdup2(_ALLOC_ID_, &dest->text[i].prop_ptr, source->text[i].prop_ptr);
    my_strdup2(_ALLOC_ID_, &dest->text[i].txt_ptr, source->text[i].txt_ptr);
    my_strdup2(_ALLOC_ID_, &dest->text[i].font, source->text[i].font);
    my_strdup2(_ALLOC_ID_, &dest->text[i].floater_instname, source->text[i].floater_instname);
    my_strdup2(_ALLOC_ID_, &dest->text[i].floater_ptr, source->text[i].floater_ptr);
  }

  dest->maxw = dest->wires = source->wires;
  my_realloc(_ALLOC_ID_, &dest->wire, dest->wires * sizeof(xWire));
  for(i = 0;i<dest->wires; ++i) {
    dest->wire[i] = source->wire[i];
    dest->wire[i].prop_ptr = NULL;
    dest->wire[i].node = NULL;
    my_strdup2(_ALLOC_ID_, &dest->wire[i].prop_ptr, source->wire[i].prop_ptr);
  }

  dest->maxs = dest->symbols = source->symbols;
  my_realloc(_ALLOC_ID_, &dest->sym, dest->symbols * sizeof(xSymbol));
  for(i = 0;i<dest->symbols; ++i) {
    copy_symbol(i, &dest->sym[i], &source->sym[i]);
  } 
}

static int is_empty_schematic(Xschem_ctx *c)
{
  int i,  res = 1;

  if(c->wires > 0) res = 0;
  if(c->instances > 0) res = 0;
  if(c->texts > 0) res = 0;
  for(i = 0; i < cadlayers; i++) {
    if(c->rects[i] > 0) res = 0;
    if(c->arcs[i] > 0) res = 0;
    if(c->polygons[i] > 0) res = 0;
    if(c->lines[i] > 0) res = 0;
  }
  return res;
}

static int update_save_xctx(Xschem_ctx *new, Xschem_ctx *old)
{
  int i;

  if(window_count) {
    /* a tab with the `new` schematic is already present. Do nothing. */
    for(i = 0; i < MAX_NEW_WINDOWS; ++i) {
      if(save_xctx[i] && save_xctx[i] == new) {
        dbg(1, ("update_save_xctx(): tab with new schematic already present: do nothing\n"));
        return 0;
      }
    }

    for(i = 0; i < MAX_NEW_WINDOWS; ++i) {
      if(save_xctx[i] && save_xctx[i] == old) {
        dbg(1, ("update_save_xctx(): save_xctx[%d]=%p found, updating\n", i, save_xctx[i]));
        save_xctx[i] = new;
        return 1;
      }
    }     
  }
  return 0;
}

static int check_in_save_xctx(Xschem_ctx *ctx)
{   
  int i; 
  if(window_count) {
    for(i = 0; i < MAX_NEW_WINDOWS; ++i) {
      if(save_xctx[i] == ctx) {
        dbg(1, ("check_in_save_xctx(): found another tab showing %s\n", ctx->current_name));
        return i;
      }
    }     
  } 
  return -1; /* not found */
} 

/* search fork hash table by value instead of by key, to compare the exact xctx pointer */
static int is_in_fork_sch(Xschem_ctx *ctx)
{
  int i;
  Ptr_hashentry *entry = NULL;
  if(fork_table.table) for(i = 0; i < fork_table.size; ++i) {
    entry = fork_table.table[i];
    while(entry) {
      Xschem_ctx *fork_ctx = entry->value;
      if(fork_ctx == ctx) {
        return 1;
      }
      entry = entry->next;
    }
  }
  return 0;
}

#if 0
/* caller should free returned string */
static char *get_new_fork_sch_key(const char *key)
{
  char *new_key = NULL;
  int cnt = 0;
  Ptr_hashentry *entry;
  
  my_strdup2(_ALLOC_ID_, &new_key, key);
  while((entry = ptr_hash_lookup(&fork_table, new_key, NULL, XLOOKUP))) {
    my_free(_ALLOC_ID_, &new_key);
    cnt++;
    my_mstrcat(_ALLOC_ID_, &new_key, key, "-", my_itoa(cnt), NULL);
  }
  return new_key;
}
#endif

#if 0
static Ptr_hashentry *fork_sch_hash(Xschem_ctx *ctx, int what)
{
  Ptr_hashentry* entry = NULL;
  char addr[64];
  char *key = NULL;

  if(!ctx) return NULL;
  my_snprintf(addr, S(addr), "%p", (void *)ctx);
  my_mstrcat(_ALLOC_ID_, &key, addr, "_", ctx->current_name, NULL);
  entry = ptr_hash_lookup(&fork_table, key, ctx, what);
  my_free(_ALLOC_ID_, &key);
  return entry;
}
#endif

/* what: 
 *   1: insert current schematic
 *   2: insert copy of current schematic
 *   3: lookup schematic indicated in `sch_name` and switch to it
 *   4: free data
 *   5: get info
 *   6: free indicated `sch_name`
 *   7: lookup sch_name, return 1 if found, 0 if not
 * flags:
 *   also passed to sch_deep_copy()
 *   1: set window/tab title
 *   2: sch_deep_copy will copy only metadata (no schematic objects) used to create an empty schematic.
 *   4: draw schematic when switching
 *   8: do not uniquify name when copying (what == 2)
 *  16: copy undo pointers and undo directory
 *  32: for fork_sch(6, ...): only delete hash table entry, do not delete schematic data
 *  64: for fork_sch(3, ...): delete pre-existing schematic also if modified.
 * returns: 
 *   1: all ok
 *   0: some error.
 */
int fork_sch(int what, const char *sch_name, int flags, int dbglev)
{
  Ptr_hashentry *entry;
  int i;
  int ret = 0;
  
  if(what == 1) { /* save current schematic in hash table */
    Xschem_ctx *xctx_save = xctx;
    dbg(1, ("*** Insert ***\n"));
    if(fork_table.table == NULL) {
      dbg(1, ("init hash table\n"));
      ptr_hash_init(&fork_table, fork_hash_size);
    }
    if(!is_empty_schematic(xctx) && !ptr_hash_lookup(&fork_table, sch_name, NULL, XLOOKUP)) {
      ret = 1;
      dbg(1, ("Saving: %p  %s as %s\n", xctx, xctx->current_name, sch_name));
      /* my_strncpy(xctx->current_name, sch_name, S(xctx->current_name)); */
      ptr_hash_lookup(&fork_table, sch_name, xctx, XINSERT_NOREPLACE);

      /* create an empty schematic */
      xctx = NULL;
      alloc_xschem_data(xctx_save->top_path, xctx_save->current_win_path);
      sch_deep_copy(xctx, xctx_save, "", 2 | flags); /* 2 flag: don't copy schematic data */
      set_unique_sch_name(xctx, "untitled.sch");
      update_save_xctx(xctx, xctx_save);
      dbg(1, ("creating: %p  %s\n", xctx, xctx->current_name));
      if(has_x) {
        if(flags & 1) set_modify(-1);
        if(flags & 4) draw();
      }

    } else {
      dbg(dbglev, ("Not saving: %s already present or empty\n", sch_name));
    }

  } else if(what == 2) { /* copy current schematic if not already present */
    dbg(1, ("*** Store copy ***\n"));
    if(fork_table.table == NULL) {
      dbg(1, ("init hash table\n"));
      ptr_hash_init(&fork_table, fork_hash_size);
    }
    if(!is_empty_schematic(xctx) && !ptr_hash_lookup(&fork_table, sch_name, NULL, XLOOKUP)) {
      Xschem_ctx *xctx_save;
      ret = 1;
      xctx_save = xctx; /* save current schematic */
      xctx = NULL;
      alloc_xschem_data(xctx_save->top_path, xctx_save->current_win_path);
      sch_deep_copy(xctx, xctx_save, sch_name, flags);
      dbg(1, ("store copy: %s as %s\n", xctx->current_name, sch_name));
      /* my_strncpy(xctx->current_name, sch_name, S(xctx->current_name)); */
      ptr_hash_lookup(&fork_table, xctx->current_name, xctx, XINSERT_NOREPLACE);
      xctx = xctx_save; /* restore current schematic */
    } else {
      dbg(dbglev, ("Not saving: %s already present or empty\n", sch_name));
    }

  } else if(what == 3 && fork_table.table) { /* lookup schematic given in `sch_name` and switch to it */
    int modified = xctx->modified;
    dbg(1, ("*** Lookup %s ***\n", sch_name));
    if( (entry = ptr_hash_lookup(&fork_table, sch_name, NULL, XLOOKUP)) &&
         entry->value != xctx) {
      Xschem_ctx *new_xctx = entry->value;
      int schedule_delete = 0;
      if(check_in_save_xctx(new_xctx) < 0) { /* Only do something if not already in a tab/win */
        ret = 1;
        /* save current schematic or shred it if empty */
        if((flags & 64) || is_empty_schematic(xctx) || !modified) { /* shred current schematic*/
          if(!is_in_fork_sch(xctx)) {
            schedule_delete = 1;
            dbg(1, ("schedule deletion of empty or unmodified schematic: %p  %s\n",
                    xctx, xctx->current_name));
          }
        }
        if((flags & 64) || !modified) {
          dbg(1, ("sch_fork 3: update current_win_path; %s\n", xctx->current_win_path));
          /* set window paths to current */
          my_strdup2(_ALLOC_ID_, &new_xctx->top_path, xctx->top_path);
          my_strdup2(_ALLOC_ID_, &new_xctx->current_win_path, xctx->current_win_path);
          inherit_graphic_context(new_xctx, xctx);
          update_save_xctx(new_xctx, xctx);
        }
        if(schedule_delete) {
          dbg(1, ("deleting empty or unmodified schematic: %p  %s\n", xctx, xctx->current_name));
          delete_schematic_data(0); /* no reason to save empty junk */
        }
        if((flags & 64) || !modified) {
          xctx = new_xctx;
          set_tcl_netlist_type(xctx);
          if(has_x) {
            if(flags & 1) set_modify(-1);
            if(flags & 4) zoom_full(1, 0, 1 + 2 * tclgetboolvar("zoom_full_center"), 0.97);
          }
        } else{
          dbg(dbglev, ("current schematic is modified: do nothing: %p  %s\n", xctx, xctx->current_name));
        }
      } else {
        dbg(dbglev, ("Another window / tab already contains %s\n", sch_name));
      }
    } else {
      dbg(dbglev, ("Schematic to lookup not found or already current: %s\n", sch_name));
    }

  } else if(what == 4 && fork_table.table) { /* free data */
    dbg(1, ("*** Delete ***\n"));
    /* we do it here because delete_schematic_data() will do it after swapping xctx;
     * if it does an `unselect_all(1)` (draw) as it used to do (now fixed to (0), but anyway...) 
     * program will crash due to missing pixmap / surfaces */
    unselect_all(0);
    for(i = 0; i < fork_table.size; ++i) {
      entry = fork_table.table[i];
      while(entry) {
        Xschem_ctx *new_xctx = entry->value;
        /* do not zap the schematic we are into or schematic in another window / tab */
        if( new_xctx != xctx && check_in_save_xctx(new_xctx) < 0) {
          Xschem_ctx *xctx_save = xctx;
          xctx = new_xctx;
          dbg(1, ("deleting: %p  %s saved as %s\n", xctx, xctx->current_name, entry->token));
          delete_schematic_data(0);
          ret = 1;
          xctx = xctx_save;
        } else {
          dbg(dbglev, 
            ("Can not delete the schematic we are in or present in another window/tab\n"));
        }
        entry = entry->next;
      }
    }
    ptr_hash_free(&fork_table, NULL);


  } else if(what == 5) { /* info */
    ret = 1;
    info("*** Info ***\n");
    info("current: %p  %s\n", xctx, xctx->current_name);
    if(fork_table.table) {
      for(i = 0; i < fork_table.size; ++i) {
        entry = fork_table.table[i];
        while(entry) {
          Xschem_ctx *stored_xctx = (Xschem_ctx *) entry->value;
          info(" stored: %p  %s, saved as %s\n", stored_xctx, stored_xctx->current_name, entry->token);
          entry = entry->next;
        }
      }
    }


  } else if(what == 6) { /* delete specified `sch_name` */
    if((entry = ptr_hash_lookup(&fork_table, sch_name, NULL, XLOOKUP))) {
      Xschem_ctx *new_xctx = entry->value;

      /* only delete hash entry */
      if(flags & 32) {
        dbg(1, ("fork_sch(): delete only hash entry: %s\n", sch_name));
        ptr_hash_lookup(&fork_table, sch_name, NULL, XDELETE);
      /* do not zap the schematic we are into or schematic in another window / tab */
      } else if(new_xctx != xctx && check_in_save_xctx(new_xctx) < 0) {
        Xschem_ctx *xctx_save = xctx; /* save current schematic */
        ptr_hash_lookup(&fork_table, sch_name, NULL, XDELETE);
        xctx = new_xctx;
        dbg(1, ("deleting: %p  %s saved as %s\n", xctx, xctx->current_name, sch_name));
        delete_schematic_data(0);
        ret = 1;
        xctx = xctx_save; /* restore current schematic */
      } else {
        dbg(dbglev, ("can not delete the schematic we are in or a schematic in another window / tab\n"));
      }
    } else {
      dbg(dbglev, ("schematic to delete not found:%s\n", sch_name));
    }
  } else if(what == 7) { /* lookup sch_name, return 1 if found */
    if(ptr_hash_lookup(&fork_table, sch_name, NULL, XLOOKUP)) {
      ret = 1;
    }
  }

  return ret;
}

int preview_window(const char *what, const char *win_path, const char *fname)
{
  int result = 0;
  static int last_preview = 0;
  static char *current_file[10] = {NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL};
  /* save pointer to current schematic context structure */
  Xschem_ctx *save_xctx = NULL;
  /* save pointer to current schematic context structure */
  static Xschem_ctx *preview_xctx[10] = {NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL};
  static Tk_Window tkpre_window[10] = {NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL};
  static int semaphore=0;

  /* avoid reentrant calls for example if an alert box is displayed while loading file to preview,
   * and an Expose event calls another preview draw */
  if(semaphore) {
    info("  preview_window(): semaphore=%d, returning\n", semaphore);
    return 0;
  }
  ++semaphore;
  dbg(1, ("preview_window(): what=%s, win_path=%s, fname=%s last_preview==%d\n",
     what, win_path ? win_path : "<NULL>", fname ? fname : "<NULL>", last_preview));
  dbg(1, ("------\n"));
  if(!strcmp(what, "create") && last_preview < 10) {
    int i;
    dbg(1, ("preview_window() create, save ctx, win_path=%s\n", win_path));

    for(i = 0; i < 10; i++) {
      if(tkpre_window[i] == NULL) break;
    }
    dbg(1, ("preview_window(): create slot %d\n", i));
    if(i < 10) {
      tkpre_window[i] = Tk_NameToWindow(interp, win_path, mainwindow);
      if(tkpre_window[i]) {
        Tk_MakeWindowExist(tkpre_window[i]);
        result = 1;
        last_preview++;
      }
    }
  }
  else if(!strcmp(what, "draw") ) {
    int i, save_grid = tclgetboolvar("draw_grid");
    /* tclvareval("save_ctx ", xctx->current_win_path, NULL); */
    for(i = 0; i < 10; i++) {
      if(Tk_NameToWindow(interp, win_path, mainwindow) == tkpre_window[i] && tkpre_window[i]) break;
    }
    dbg(1, ("preview_window(): draw slot %d\n", i));
    if(i < 10) {
      save_xctx = xctx; /* save current schematic */
      xctx = preview_xctx[i];
      if(fname && fname[0] && (!current_file[i] || strcmp(fname, current_file[i])) ) {
        if(current_file[i]) {
          delete_schematic_data(1);
        }
        my_strdup(_ALLOC_ID_, &current_file[i], fname);
        xctx = NULL;      /* reset for preview */
        alloc_xschem_data(save_xctx->top_path, save_xctx->current_win_path); /* alloc data into xctx */
        init_pixdata(); /* populate xctx->fill_type array that is used in create_gc() to set fill styles */
        preview_xctx[i] = xctx;
        preview_xctx[i]->window = Tk_WindowId(tkpre_window[i]);
        create_gc();
        enable_layers();
        build_colors(0.0, 0.0);
        resetwin(1, 0, 1, 0, 0);  /* create preview pixmap.  resetwin(create_pixmap, clear_pixmap, force) */
        dbg(1, ("preview_window() draw, load schematic\n"));
        load_schematic(1,fname, 0x1e, 1);
      } else {
        if(xctx) resetwin(1, 1, 0, 0, 0);  /* resetwin(create_pixmap, clear_pixmap, force) */
      }
      Tcl_SetVar(interp, "draw_grid", "0", TCL_GLOBAL_ONLY);
      zoom_full(1, 0, 1 + 2 * tclgetboolvar("zoom_full_center"), 0.97); /* draw */
      Tcl_SetVar(interp, "draw_grid", save_grid ? "1" : "0",  TCL_GLOBAL_ONLY);
      xctx = save_xctx;
      result = 1;
    }
    /* if(xctx->current_win_path) tclvareval("restore_ctx ", xctx->current_win_path, NULL); */
  }
  else if(!strcmp(what, "destroy") || !strcmp(what, "close")) {
    int i;
    dbg(1, ("preview_window(): %s\n", what));
    for(i = 0; i < 10; i++) {
      if(Tk_NameToWindow(interp, win_path, mainwindow) == tkpre_window[i] && tkpre_window[i]) break;
    }
    if(i < 10) {
      dbg(1, ("  preview_window(): %s slot %d\n", what, i));
      if(preview_xctx[i]) {
        dbg(1, ("  slot found\n"));
        save_xctx = xctx; /* save current schematic */
        xctx = preview_xctx[i];
        if(current_file[i]) {
          delete_schematic_data(1);
          preview_xctx[i] = NULL;
        }
        my_free(_ALLOC_ID_, &current_file[i]);
        xctx = save_xctx; /* restore schematic */
        save_xctx = NULL;
        result = 1;
      }
      /* set_modify(-1); */ /* no more needed as load_schematic() called with reset_undo=0 */
      if(!strcmp(what, "destroy")) {
        Tk_DestroyWindow(tkpre_window[i]);
      }
      tkpre_window[i] = NULL;
      last_preview--;
    }
  }
  semaphore--;
  return result;
}

/* win_path: window path (.drw, .x2.drw, ...) or filename (poweramp.sch) */
int get_tab_or_window_number(const char *win_path)
{
  int i, n = -1;
  Xschem_ctx *ctx, **save_xctx = get_save_xctx();
  for(i = 0; i < MAX_NEW_WINDOWS; ++i) {
    if(save_xctx[i] && save_xctx[i]->current_win_path && !strcmp(win_path, save_xctx[i]->current_win_path)) {
      n = i;
      break;
    }
  }
  if(n == -1) {
    for(i = 0; i < MAX_NEW_WINDOWS; ++i) {
      /* if only one schematic it is not yet saved in save_xctx */
      if(get_window_count() == 0 && i == 0)  {
        ctx = xctx;
      } else {
        ctx = save_xctx[i];
      }
      if(ctx && !strcmp(win_path, get_cell_w_ext(ctx->current_name, 0))) {
        n = i;
        break;
      }
    }
  }
  return n;
}

/* swap primary view (.drw) with first valid tab (x1.drw, x2.drw, ...)
 * used for window close ('xschem exit' command) */
char *swap_tabs(void)
{
  int i = 0, j;
  int wc = window_count;
  if(!tclgetboolvar("tabbed_interface")) return NULL;
  if(wc) {
    Xschem_ctx *ctx;
    char *tmp;
    char *wp_i = NULL, *wp_j = NULL;
    for(j = 1; j < MAX_NEW_WINDOWS; j++) {
      if(save_xctx[j]) break;
    }
    if(j >= MAX_NEW_WINDOWS) {
      info("swap_tabs(): no tab to swap to found\n");
      return NULL;
    }
    if(!save_xctx[i]) {
      info("swap_tabs(): no tab to swap from found\n");
      return NULL;
    }

    my_strdup2(_ALLOC_ID_, &wp_i, save_xctx[i]->current_win_path);
    my_strdup2(_ALLOC_ID_, &wp_j, save_xctx[j]->current_win_path);

    dbg(1, ("swap_tabs(): %s <--> %s\n", wp_i, wp_j));

    if(tclgetboolvar("preserve_undo")) {
      /* update undo pointers in save table, swap winpath in keys */
      /* replace  xctx->current_win_path with save_xctx[i]->current_win_path in hash keys */
      save_undo_table(save_xctx[j]->current_win_path,  save_xctx[i]->current_win_path, XREPLACE_WINPATH);
    }

    /* swap tcl contexts */
    /* most general scenario is that we are swapping tab 'i' (0) with tab 'j' and we are in tab 'k' */
    tclvareval("save_ctx ","_temp2", NULL);     /* save ctx tab 'k' */
    tclvareval("restore_ctx ", wp_i, NULL);     /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("save_ctx ", "_temp", NULL);     /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("restore_ctx ", wp_j, NULL);     /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("save_ctx ", wp_i, NULL);        /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("restore_ctx ", "_temp", NULL);  /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("save_ctx ", wp_j, NULL);        /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("delete_ctx _temp", NULL);       /* delete temporary ctx */
    tclvareval("restore_ctx ", "_temp2", NULL); /* restore ctx tab 'k' */
    tclvareval("delete_ctx _temp2", NULL);      /* delete temporary ctx */

    /* swap xschem xctx structs */
    ctx = save_xctx[i];
    save_xctx[i] = save_xctx[j];
    save_xctx[j] = ctx;

    /* re-swap window paths */
    SWAP(save_xctx[i]->current_win_path, save_xctx[j]->current_win_path, tmp);

    /* update filenames on tab buttons */
    ctx = xctx;
    xctx = save_xctx[i];
    set_modify(-1);
    xctx = save_xctx[j];
    set_modify(-1);
    xctx = ctx;
    set_modify(-1);
    /* set context to tab that is about to be deleted */
    new_schematic("switch", save_xctx[j]->current_win_path, NULL, 1);
    my_free(_ALLOC_ID_, &wp_i);
    my_free(_ALLOC_ID_, &wp_j);
  }
  dbg(1, ("swap_tabs: returning: %s\n", save_xctx[j]->current_win_path));
  return save_xctx[j]->current_win_path;
}

/* swap primary view (.drw) with first valid window (x1.drw, x2.drw, ...)
 * used for window close ('xschem exit' command)
 * if dr == 1 do draw and don't move following window onto first. This is used if
 * primary windows is about to be deleted
 * return:
 *   the geometry of the next window that will become the main window after main window deletion */
char *swap_windows(int dr, char **geom)
{
  int i = 0, j;
  int wc = window_count;

  if(geom) *geom = "";
  if(tclgetboolvar("tabbed_interface")) return NULL;
  if(wc) {
    Xschem_ctx *ctx;
    char *tmp;
    char *wp_i = NULL, *wp_j = NULL;
    Window window;
    static char next_win_geometry[80];

    for(j = 1; j < MAX_NEW_WINDOWS; j++) {
      if(save_xctx[j]) break;
    }
    if(j >= MAX_NEW_WINDOWS) {
      info("swap_windows(): no tab to swap to found\n");
      return NULL;
    }
    if(!save_xctx[i]) {
      info("swap_windows(): no tab to swap from found\n");
      return NULL;
    }

    my_strdup2(_ALLOC_ID_, &wp_i, save_xctx[i]->current_win_path);
    my_strdup2(_ALLOC_ID_, &wp_j, save_xctx[j]->current_win_path);

    dbg(1, ("swap_windows(): %s <--> %s\n", wp_i, wp_j));

    /* get sub-window geometry and position. primary window wp_i will be sized and moved there. */
    tclvareval("wm geometry ", save_xctx[j]->top_path, NULL);
    my_snprintf(next_win_geometry, S(next_win_geometry), "%s", tclresult());
    dbg(1, ("next_win_geometry(%s) = %s\n", save_xctx[j]->current_win_path, next_win_geometry));

    if(tclgetboolvar("preserve_undo")) {
      /* update undo pointers in save table, swap winpath in keys */
      /* replace  xctx->current_win_path with save_xctx[i]->current_win_path in hash keys */
      save_undo_table(save_xctx[j]->current_win_path,  save_xctx[i]->current_win_path, XREPLACE_WINPATH);
    } 

    /* swap tcl contexts */
    /* most general scenario is that we are swapping tab 'i' (0) with tab 'j' and we are in tab 'k' */
    tclvareval("save_ctx ","_temp2", NULL);     /* save ctx tab 'k' */
    tclvareval("restore_ctx ", wp_i, NULL);     /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("save_ctx ", "_temp", NULL);     /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("restore_ctx ", wp_j, NULL);     /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("save_ctx ", wp_i, NULL);        /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("restore_ctx ", "_temp", NULL);  /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("save_ctx ", wp_j, NULL);        /* swap ctx of tab 'i' with tab 'j' */
    tclvareval("delete_ctx _temp", NULL);       /* delete temporary ctx */
    tclvareval("restore_ctx ", "_temp2", NULL); /* restore ctx tab 'k' */
    tclvareval("delete_ctx _temp2", NULL);      /* delete temporary ctx */

    /* swap xschem xctx structs */
    ctx = save_xctx[i];
    save_xctx[i] = save_xctx[j];
    save_xctx[j] = ctx;

    /* re-swap window paths */
    SWAP(save_xctx[i]->top_path, save_xctx[j]->top_path, tmp);
    SWAP(save_xctx[i]->current_win_path, save_xctx[j]->current_win_path, tmp);
    /* re-swap window IDs */
    SWAP(save_xctx[i]->window, save_xctx[j]->window, window);

    new_schematic("switch", wp_i, "", 0);
    /* move primary window to location of deleted window */
    resetwin(1, 1, 1, 0, 0);

    new_schematic("switch", wp_j, "", 0);
    resetwin(1, 1, 1, 0, 0);

    my_free(_ALLOC_ID_, &wp_i);
    my_free(_ALLOC_ID_, &wp_j);
    my_strdup2(_ALLOC_ID_, &old_win_path, "");
    if(dr) draw();
    if(geom) *geom =  next_win_geometry;
  }
  dbg(1, ("swap_windows: returning: %s\n", save_xctx[j]->current_win_path));
  return save_xctx[j]->current_win_path;
}

/* check if filename is already loaded into a tab or window */
/* ....                        */
#if 0
Xschem_ctx *check_loaded(const char *f)
{
  int i;
  Xschem_ctx *ctx, *found = NULL;
  if(!f) return found;
  for(i = 0; i < MAX_NEW_WINDOWS; ++i) {
    dbg(1, ("window_count=%d i=%d\n", window_count, i));
    /* if only one schematic it is not yet saved in save_xctx */
    if(window_count == 0 && i == 0)  {
      ctx = xctx;
    } else {
      ctx = save_xctx[i];
    }
    if(ctx && ctx->sch[ctx->currsch]) {
      dbg(1, ("%s <--> %s\n", ctx->sch[ctx->currsch], f));
      if(!strcmp(ctx->sch[ctx->currsch], f)) {
        dbg(1, ("check_loaded(): f=%s, sch=%s\n", f, ctx->sch[ctx->currsch]));
        found = ctx;
        break;
      }
    }
  }
  return found;
}
#endif

/* win_path: .drw for main (first) window, .x1.drw, ... for additional windows */
static int switch_window(int *window_count, const char *win_path, int tcl_ctx)
{
  int n;
  char *my_win_path = NULL;
  Tk_Window tkwin=NULL;
  dbg(1, ("switch_window(): win_path=%s tcl_ctx=%d\n", win_path, tcl_ctx));
  if(xctx->semaphore) return 1; /* some editing operation ongoing. do nothing */
  if(!win_path) {
    info("switch_window(): no filename or window path given\n");
    return 1;
  }
  if(win_path && !strcmp(win_path, "previous")) {
    return 1; /* not used in window interface, only for tabbed interface */
  }
  if(!strcmp(win_path, xctx->current_win_path)) return 0; /* already there */
  n = get_tab_or_window_number(win_path);
  if(n == -1) {
    info("new_schematic(\"switch\"...): no window to switch to found: %s\n", win_path);
    return 1;
  }
  if(*window_count) {
    if(n == 0) my_strdup2(_ALLOC_ID_, &my_win_path, ".drw");
    else my_strdup2(_ALLOC_ID_, &my_win_path, save_xctx[n]->current_win_path);
    /* build my_win_path since win_path can also be a filename */
    dbg(1, ("new_schematic(\"switch\"...): %s\n", my_win_path));
    if(has_x) {
      tkwin =  Tk_NameToWindow(interp, my_win_path, mainwindow); /* NULL if win_path not existing */
      if(!tkwin) {
        info("new_schematic(\"switch\",...): Warning: %s has been destroyed\n", win_path);
        goto ret_1;
      }
    }
    /* if window was closed then tkwin == 0 --> do nothing */
    if((!has_x || (tkwin && has_x)) && n >= 0 && n < MAX_NEW_WINDOWS) {

      if(tcl_ctx) tclvareval("save_ctx ", xctx->current_win_path, NULL);
      xctx = save_xctx[n];
      if(tcl_ctx) {
        tclvareval("restore_ctx ", win_path, NULL);
        tclvareval("housekeeping_ctx", NULL);
      }
      if(tcl_ctx && has_x) tclvareval("reconfigure_layers_button {}", NULL);
      set_modify(-1); /* sets window title */
      goto ret_0;
    } else goto ret_1;
  }
  info("No additional windows are present\n");
  ret_0:
  if(my_win_path) my_free(_ALLOC_ID_, &my_win_path);
  return 0;
  ret_1:
  if(my_win_path) my_free(_ALLOC_ID_, &my_win_path);
  return 1;
}

/* win_path: .drw for main (first) tab, .x1.drw, ... for additional tabs */
static int switch_tab(int *window_count, const char *win_path, int dr)
{
  int n;
  int save_menu_removed, save_fullscreen, save_toolbar_visible;
  char *new_path = NULL;
  my_strdup2(_ALLOC_ID_, &new_path, win_path);
  dbg(1, ("switch_tab(): win_path=%s\n", win_path));
  if(xctx->semaphore) goto ret_1; /* some editing operation ongoing. do nothing */
  if(!win_path) {
    info("switch_tab(): no filename or window path given\n");
    goto ret_1;
  }

  if(win_path && !strcmp(win_path, "previous")) {
    my_strdup2(_ALLOC_ID_, &new_path, tcleval("tab_queue PREVIOUS"));
  }

  if(!strcmp(new_path, xctx->current_win_path)) goto ret_0;
  n = get_tab_or_window_number(new_path);
  if(n == -1) {
    info("new_schematic(\"switch_tab\"...): no tab to switch to found: %s\n", new_path);
    goto ret_1;
  }
  if(*window_count) {
    dbg(1, ("new_schematic() switch_tab: %s\n", new_path));
    /* if no matching tab found --> do nothing */
    if(n >= 0 && n < MAX_NEW_WINDOWS) {
      tclvareval("save_ctx ", xctx->current_win_path, NULL);
      /* xctx->menu_removed should be unique for all tabs in tabbed interface */
      /* same for tcl vars fullscreen and toolbar_visible */
      save_menu_removed =  xctx->menu_removed;
      save_fullscreen = tclgetintvar("fullscreen");
      save_toolbar_visible = tclgetintvar("toolbar_visible");

      xctx = save_xctx[n];
      tclvareval("restore_ctx ", new_path, NULL);
      tclvareval("housekeeping_ctx", NULL);

      xctx->menu_removed = save_menu_removed;
      tclsetintvar("fullscreen", save_fullscreen);
      tclsetintvar("toolbar_visible", save_toolbar_visible);

      if(has_x) tclvareval("reconfigure_layers_button {}", NULL);
      xctx->window = save_xctx[0]->window;
      if(dr) resetwin(1, 1, 1, 0, 0);
      set_modify(-1); /* sets window title */
      if(dr) draw();
      tcleval("tab_queue STORE");
      goto ret_0;
    } else {
      goto ret_1;
    }
  }
  info("No tabs are present\n");
  ret_0:
  if(new_path) my_free(_ALLOC_ID_, &new_path);
  return 0;
  ret_1:
  if(new_path) my_free(_ALLOC_ID_, &new_path);
  return 1;
}

/* non NULL and not empty win_path is used to avoid warning for duplicated filenames */
/* dr: 1 : draw
       2 : draw without doing a fullzoom
*/
static void create_new_window(int *window_count, const char *win_path, const char *fname, int dr)
{
  double save_lw = xctx->lw;
  Window win_id = 0LU;
  char *window_path = NULL;
  char *toppath = NULL;
  int i, n, loaded = 0, confirm = 1;

  dbg(1, ("new_schematic() create: fname=%s *window_count = %d\n", fname, *window_count));

  if(win_path && win_path[0]) confirm = 0;
  if(fname && fname[0] && check_loaded(xctx, rel_sym_path(fname))) {
    loaded = 1;
    if(confirm) {
      char msg[PATH_MAX+100];
      my_snprintf(msg, S(msg),
         "tk_messageBox -type okcancel -icon warning -parent [xschem get topwindow] "
         "-message {Warning: %s already open.}", fname);
      if(has_x) {
        tcleval(msg);
        if(strcmp(tclresult(), "ok")) return;
      }
      else {
        info("create_new_window: %s already open.", fname);
        return;
      }
    }
  }
  if(*window_count == 0) {
    for(i = 0; i < MAX_NEW_WINDOWS; ++i) {
      save_xctx[i] = NULL;
    }
    save_xctx[0] = xctx; /* save current schematic */
  }
  if(*window_count + 1 >= MAX_NEW_WINDOWS) {
    info("new_schematic(\"create\"...): no more free slots\n");
    return; /* no more free slots */
  }
  tclvareval("save_ctx ", xctx->current_win_path, NULL);
  (*window_count)++;
  if(has_x) {
    tclvareval("catch {[xschem get top_path].menubar entryconfigure Simulate -background $simulate_bg}", NULL);
    tcleval(".menubar.view entryconfigure {Tabbed interface} -state disabled");
  }
  n = -1;
  for(i = 1; i < MAX_NEW_WINDOWS; ++i) { /* search 1st free slot */
    if(save_xctx[i] == NULL) {
      last_created_window = n = i;
      break;
    }
  }
  if(n == -1) {
    info("new_schematic(\"create\"...): no more free slots\n");
    return;
  }
  if(win_path && win_path[0] == '.') {
    my_mstrcat(_ALLOC_ID_, &window_path, win_path, ".drw", NULL);
    my_mstrcat(_ALLOC_ID_, &toppath, win_path, NULL);
  } else {
    my_mstrcat(_ALLOC_ID_, &window_path, ".x", my_itoa(n), ".drw", NULL);
    my_mstrcat(_ALLOC_ID_, &toppath, ".x", my_itoa(n), NULL);
  }
  if(has_x) {
    tclvareval("toplevel ", toppath, " -bg {} -width 400 -height 400 -takefocus 0", NULL);
    tclvareval("build_widgets ", toppath, NULL);
    tclvareval("pack_widgets ", toppath, NULL);
    Tk_MakeWindowExist(Tk_NameToWindow(interp, window_path, mainwindow));
    win_id = Tk_WindowId(Tk_NameToWindow(interp, window_path, mainwindow));
    Tk_ChangeWindowAttributes(Tk_NameToWindow(interp, window_path, mainwindow), CWBackingStore, &winattr);
  }
  old_xctx = xctx;
  xctx = NULL;
  alloc_xschem_data(toppath, window_path); /* alloc data into xctx */
  xctx->netlist_type = CAD_SPICE_NETLIST; /* for new windows start with spice netlist mode */
  tclsetvar("netlist_type","spice");
  init_pixdata();/* populate xctx->fill_type array that is used in create_gc() to set fill styles */
  save_xctx[n] = xctx;
  dbg(1, ("new_schematic() draw, load schematic\n"));
  if(has_x) xctx->window = win_id;
  xctx->menu_removed = save_xctx[0]->menu_removed;
  xctx->lw = save_lw; /* preserve line width on new tabs*/
  set_snap(0); /* set default value specified in xschemrc as 'snap' else CADSNAP */
  set_grid(0); /* set default value specified in xschemrc as 'grid' else CADGRID */
  if(has_x) create_gc();
  enable_layers();
  build_colors(0.0, 0.0);
  resetwin(1, 0, 1, 0, 0);  /* resetwin(create_pixmap, clear_pixmap, force, w, h) */
  if(!loaded && !(dr & 2)) {
    xctx->zoom = CADINITIALZOOM;
    xctx->mooz = 1 / CADINITIALZOOM;
    xctx->xorigin = CADINITIALX;
    xctx->yorigin = CADINITIALY;
  } else {
    xctx->zoom = old_xctx->zoom;
    xctx->mooz =old_xctx->mooz;
    xctx->xorigin =old_xctx->xorigin;
    xctx->yorigin =old_xctx->yorigin;
  }
  load_schematic(1, fname, 1, confirm);
  if(!loaded && (dr & 1) && !(dr & 2) ) xctx->pending_fullzoom=1;
  tclvareval("set_bindings ", window_path, NULL);
  if(has_x) {
    tclvareval("set_geom ", toppath, " [xschem get current_name]", NULL);
  }
  tclvareval("set_replace_key_binding ", window_path, NULL);
  tclvareval("save_ctx ", window_path, NULL);
  tcleval("eval_user_startup_commands");
  /* restore previous context,
   * because the Expose event after new window creation does a context switch prev win -> new win
   *
   * tclvareval("restore_ctx ", prev_window, NULL);
   * new_schematic("switch", prev_window, "", 1);
   */
  tclvareval("housekeeping_ctx", NULL);
  if(has_x) windowid(toppath);
  my_free(_ALLOC_ID_, &window_path);
  my_free(_ALLOC_ID_, &toppath);
}

/* non NULL and not empty noconfirm is used to avoid warning for duplicated filenames */
/* dr: 1 : draw
       2 : draw without doing a fullzoom
*/
static void create_new_tab(int *window_count, const char *noconfirm, const char *fname, int dr)
{
  char *open_path = NULL;
  char *nn = NULL;
  char *win_path = NULL;
  double save_lw = xctx->lw;
  int i, loaded = 0, confirm = 1;
  Xschem_ctx *ctx  = NULL;

  dbg(1, ("new_schematic() new_tab, creating...\n"));
  if(noconfirm && noconfirm[0]) confirm = 0;
  ctx = check_loaded(xctx, rel_sym_path(fname));
  if(ctx) my_strdup2(_ALLOC_ID_, &open_path, ctx->current_win_path);
  else  my_strdup2(_ALLOC_ID_, &open_path, "");
  if(fname && fname[0] && ctx) {
    loaded = 1;
    if(confirm) {
      char msg[PATH_MAX+100];
      my_snprintf(msg, S(msg),
         "tk_messageBox -type okcancel -icon warning -parent [xschem get topwindow] "
         "-message {Warning: %s already open.}", fname);
      if(has_x) {
        tcleval(msg);
        if(strcmp(tclresult(), "ok")) {
          switch_tab(window_count, open_path, 1);
          my_free(_ALLOC_ID_, &open_path);
          return;
        }
      }
      else {
        info("create_new_tab: %s already open: %s\n", fname, open_path);
        switch_tab(window_count, open_path, 1);
        my_free(_ALLOC_ID_, &open_path);
        return;
      }
    }
  }
  if(*window_count == 0) {
    for(i = 0; i < MAX_NEW_WINDOWS; ++i) {
      save_xctx[i] = NULL;
    }
    save_xctx[0] = xctx; /* save current schematic */
  }
  if(*window_count + 1 >= MAX_NEW_WINDOWS) {
    info("new_schematic(\"new_tab\"...): no more free slots\n");
    return; /* no more free slots */
  }
  tclvareval("save_ctx ", xctx->current_win_path, NULL);
  (*window_count)++;
  if(has_x) {
    tclvareval("[xschem get top_path].menubar entryconfigure Simulate -background $simulate_bg", NULL);
    tcleval(".menubar.view entryconfigure {Tabbed interface} -state disabled");
  }
  for(i = 1; i < MAX_NEW_WINDOWS; ++i) { /* search 1st free slot */
    if(save_xctx[i] == NULL) {
      break;
    }
  }
  if(i >= MAX_NEW_WINDOWS) {
    info("new_schematic(\"newtab\"...): no more free slots\n");
    return;
  }
  last_created_window = i;
  /* tcl code to create the tab button */
  my_strdup2(_ALLOC_ID_, &nn, my_itoa(i));
  if(has_x) {
    tclvareval(
      "button ", ".tabs.x", nn, " -padx 2 -pady 0 -takefocus 0 -anchor nw -text Tab2 "
      "-command \"xschem new_schematic switch .x", nn, ".drw\"", NULL);
    tclvareval("bind .tabs.x",nn," <ButtonPress-1> {swap_tabs %X %Y press}", NULL);
    tclvareval("bind .tabs.x",nn," <ButtonRelease-1> {swap_tabs %X %Y release}", NULL);
    tclvareval("bind .tabs.x",nn," <ButtonPress-3> {tab_context_menu %W}", NULL);
    tclvareval(
      "if {![info exists tctx::tab_bg] } {set tctx::tab_bg [",
      ".tabs.x", nn, " cget -bg]}", NULL);
    tclvareval("pack ", ".tabs.x", nn,
      " -before ", ".tabs.add -side left", NULL);
  }
  /*                                   */

  my_mstrcat(_ALLOC_ID_, &win_path, ".x", my_itoa(i), ".drw", NULL);
  old_xctx = xctx;
  xctx = NULL;
  alloc_xschem_data("", win_path); /* alloc data into xctx */
  xctx->netlist_type = CAD_SPICE_NETLIST; /* for new windows start with spice netlist mode */
  tclsetvar("netlist_type","spice");
  init_pixdata();/* populate xctx->fill_type array that is used in create_gc() to set fill styles */
  save_xctx[i] = xctx;
  dbg(1, ("new_schematic() draw, load schematic\n"));
  xctx->window = save_xctx[0]->window;
  xctx->menu_removed = save_xctx[0]->menu_removed;
  xctx->lw = save_lw; /* preserve line width on new tabs*/
  set_snap(0); /* set default value specified in xschemrc as 'snap' else CADSNAP */
  set_grid(0); /* set default value specified in xschemrc as 'grid' else CADGRID */
  if(has_x) create_gc();
  enable_layers();
  build_colors(0.0, 0.0);
  resetwin(1, 0, 1, 0, 0);  /* resetwin(create_pixmap, clear_pixmap, force, w, h) */
  tclvareval("housekeeping_ctx", NULL);
  if(!loaded && !(dr & 2)) {
    xctx->zoom = CADINITIALZOOM;
    xctx->mooz = 1 / CADINITIALZOOM;
    xctx->xorigin = CADINITIALX;
    xctx->yorigin = CADINITIALY;
  } else {
    xctx->zoom = old_xctx->zoom;
    xctx->mooz =old_xctx->mooz;
    xctx->xorigin =old_xctx->xorigin;
    xctx->yorigin =old_xctx->yorigin;
  }
  load_schematic(1,fname, 1, confirm);
  if(dr & 1) {
    if(!loaded && !(dr & 2) ) zoom_full(1, 0, 1 + 2 * tclgetboolvar("zoom_full_center"), 0.97); /* draw */
    else draw();
  }
  tcleval("tab_queue STORE");
  if(open_path) my_free(_ALLOC_ID_, &open_path);
  my_free(_ALLOC_ID_, &win_path);
  my_free(_ALLOC_ID_, &nn);
  /* xctx->pending_fullzoom=1; */
}

static void destroy_window(int *window_count, const char *win_path)
{
  int i, n, res = 1, destroyed = 0;
  Xschem_ctx *savectx;
  Tk_Window tkwin=NULL;
  savectx = xctx;
  if(*window_count) {
    char *geom = NULL;
    int close = 0;
    dbg(1, ("new_schematic() destroy {%s}\n", win_path));
    if(!win_path) {
      info("destroy_window(): no window path given\n");
      return;
    }

    /* ask to save modified hierarchy schematics not displayed */
    if(tclgetboolvar("preserve_undo")) {
      res = save_undo_table(NULL, NULL, XASK_SAVE);
    }
  
    if(res == 0) return; /* user cancel */

    dbg(1, ("destroy_window(): win_path=%s\n", win_path));
    if(xctx->modified && has_x) {
      tcleval("tk_messageBox -type okcancel  -parent [xschem get topwindow] -message \""
              "[get_cell [xschem get schname] 0]"
              ": UNSAVED data: want to close?\"");
      if(strcmp(tclresult(),"ok")==0) close = 1;
    }
    else close = 1;
    if(close && !strcmp(win_path, ".drw")) win_path = swap_windows(0, &geom);
    Tcl_ResetResult(interp);
    if(close) {

      if(has_x) {
        tkwin =  Tk_NameToWindow(interp, win_path, mainwindow); /* NULL if win_path not existing */
        if(!tkwin) info("new_schematic(\"destroy\", ...): Warning: %s has been destroyed\n", win_path);
      }
      n = -1;
      if(!has_x || tkwin) for(i = 1; i < MAX_NEW_WINDOWS; ++i) {
        if(save_xctx[i] && save_xctx[i]->current_win_path &&
           !strcmp(win_path, save_xctx[i]->current_win_path)) {
          n = i;
          break;
        }
      }
      if(n == -1) {
        info("new_schematic(\"destroy\"...): no window to destroy found: %s\n", win_path);
        return;
      }
      if(tkwin && n >= 1 && n < MAX_NEW_WINDOWS) {
        char *toplevel = NULL;
        char *win_path_copy = NULL; /* need a copy since we are deleting it */

        my_strdup2(_ALLOC_ID_, &win_path_copy, win_path);
        /* delete Tcl context of deleted schematic window */
        tclvareval("delete_ctx ", win_path, NULL);
        xctx = save_xctx[n];
        /* set saved ctx to main window if current is to be destroyed */
        if(savectx == xctx) savectx = save_xctx[0];

        if(!is_in_fork_sch(save_xctx[n])) delete_schematic_data(1);
        else {
          resetwin(0, 1, 1, 0, 0);  /* delete preview pixmap, delete cairo surfaces */
          if(has_x) free_gc();
        }

        save_xctx[n] = NULL;
        if(has_x) {
          tclvareval("winfo toplevel ", win_path_copy, NULL);
          my_strdup2(_ALLOC_ID_, &toplevel, tclresult());
          Tk_DestroyWindow(Tk_NameToWindow(interp, win_path_copy, mainwindow));
          tclvareval("destroy ", toplevel, NULL);
          my_free(_ALLOC_ID_, &toplevel);
        }
        my_free(_ALLOC_ID_, &win_path_copy);
        (*window_count)--;
        if(has_x && *window_count == 0)
          tcleval(".menubar.view entryconfigure {Tabbed interface} -state normal");

        destroyed = 1;
      }
    }
    /* following 3 lines must be done also if window not closed */
    xctx = savectx; /* restore previous schematic or main window if previous destroyed */
    if(xctx->current_win_path)
      tclvareval("restore_ctx ", xctx->current_win_path, " ; housekeeping_ctx", NULL);
    set_modify(-1); /* sets window title */

    if(destroyed && geom) { /* window was closed, user did not cancel */
      tclvareval("wm withdraw .; update; wm geometry . ", geom, "; wm deiconify .", NULL);
    }
  } else {
    info("new_schematic() destroy_window: there are no additional windows\n");
  }
}

static void destroy_tab(int *window_count, const char *win_path)
{
  int i, n, prev, res = 1;
  if(*window_count) {
    int close = 0;
    dbg(1, ("new_schematic() destroy_tab %s\n", win_path));

    if(!win_path) {
      info("destroy_tab(): no window path given\n");
      return;
    }
    if(strcmp(win_path, xctx->current_win_path)) {
      info("new_schematic(\"destroy_tab\", %s): must be in this tab to destroy\n", win_path);
      return;
    }

    /* ask to save modified hierarchy schematics not displayed */
    if(tclgetboolvar("preserve_undo")) {
      res = save_undo_table(NULL, NULL, XASK_SAVE);
    }
    if(res == 0) return; /* user cancel */

    if(xctx->modified && has_x) {
      tcleval("tk_messageBox -type okcancel  -parent [xschem get topwindow] -message \""
              "[get_cell [xschem get schname] 0]"
              ": UNSAVED data: want to close?\"");
      if(strcmp(tclresult(),"ok")==0) close = 1;
    }
    else close = 1;
    if(close && !strcmp(win_path, ".drw")) win_path = swap_tabs(); 
    Tcl_ResetResult(interp);
    if(close) {
      char *new_path = NULL;

      n = -1;
      for(i = 1; i < MAX_NEW_WINDOWS; ++i) {
        if(save_xctx[i] && save_xctx[i]->current_win_path &&
           !strcmp(win_path, save_xctx[i]->current_win_path)) {
          n = i;
          break;
        }
      }
      if(n == -1) {
        info("new_schematic(\"destroy_tab\"...): no tab to destroy found: %s\n", win_path);
        return;
      }

      my_strdup2(_ALLOC_ID_, &new_path, tcleval("tab_queue PREVIOUS"));
      tcleval("tab_queue REMOVE"); /* clear current tab from queue */
      if(n >= 1 && n < MAX_NEW_WINDOWS) {

        tclvareval("delete_ctx ", win_path, NULL);
        tclvareval("delete_tab ", win_path, NULL);
        xctx = save_xctx[n];

        if(!is_in_fork_sch(save_xctx[n])) delete_schematic_data(1);
        else {
          resetwin(0, 1, 1, 0, 0);  /* delete preview pixmap, delete cairo surfaces */
          if(has_x) free_gc();
        }


        save_xctx[n] = NULL;
        /* delete Tcl context of deleted schematic window */
        (*window_count)--;
        if(*window_count == 0) tcleval(".menubar.view entryconfigure {Tabbed interface} -state normal");
      }
      prev = get_tab_or_window_number(new_path);
      if(prev == -1) prev = 0;
      xctx = save_xctx[prev]; /* restore previous or main (.drw) schematic */
      /* seems unnecessary; previous tab save_pixmap was not deleted */
      /* resetwin(1, 0, 0, 0, 0); */ /* create pixmap.  resetwin(create_pixmap, clear_pixmap, force, w, h) */
      if(xctx->current_win_path)
         tclvareval("restore_ctx ", xctx->current_win_path, " ; housekeeping_ctx", NULL);
      resetwin(1, 1, 1, 0, 0);
      set_modify(-1); /* sets window title */
      tcleval("tab_queue STORE");
      my_free(_ALLOC_ID_, &new_path);
      draw();
    }
  } else {
    info("new_schematic() destroy_tab: there are no additional tabs\n");
  }
}

static void destroy_all_windows(int *window_count, int force)
{
  int i, res = 1;
  char *window_path = NULL;
  Xschem_ctx *savectx;
  Tk_Window tkwin=NULL;
  savectx = xctx;
  if(*window_count) {
    int close;
    dbg(1, ("new_schematic() destroy_all\n"));
    for(i = 1; i < MAX_NEW_WINDOWS; ++i) {
      if(save_xctx[i] && save_xctx[i]->current_win_path) {
        my_strdup2(_ALLOC_ID_, &window_path, save_xctx[i]->current_win_path);
      } else {
        my_strdup2(_ALLOC_ID_, &window_path, "");
      }
      if(window_path[0]) {

        if(has_x) {
          tkwin = Tk_NameToWindow(interp, window_path, mainwindow); /* NULL if win_path not existing */
        }
        if(has_x && !tkwin) info("new_schematic(\"switch\",...): Warning: %s has been destroyed\n", window_path);
        else {
          xctx = save_xctx[i];
          close = 0;

          /* ask to save modified hierarchy schematics not displayed */
          if(tclgetboolvar("preserve_undo")) {
            res = save_undo_table(NULL, NULL, XASK_SAVE);
          }
          if(res == 0) {
            my_free(_ALLOC_ID_, &window_path);
            return;
          }


          xctx->semaphore++; /* to avoid context switches when dialog below is shown */
          /* reset old focused window so callback() will force repaint on expose events */
          dbg(1, ("destroy_all_windows(): top_path=%s\n", xctx->top_path));
          if(!force && xctx->modified && has_x) {
            tcleval("tk_messageBox -type okcancel  -parent [xschem get topwindow] -message \""
                    "[get_cell [xschem get schname] 0]"
                    ": UNSAVED data: want to exit?\"");
            if(strcmp(tclresult(),"ok")==0) close = 1;
          }
          else close = 1;
          xctx->semaphore--;
          Tcl_ResetResult(interp);
          if(close) {
            char *toplevel = NULL;

            if(has_x) {
              tclvareval("winfo toplevel ", window_path, NULL);
              my_strdup2(_ALLOC_ID_, &toplevel, tclresult());
              dbg(1, ("toplevel=%s\n", toplevel));
              tclvareval("store_geom ", toplevel, " [xschem get current_name]", NULL);
            }
            /* set saved ctx to main window if previous is about to be destroyed */
            if(savectx == save_xctx[i]) {
              savectx = save_xctx[0];
              dbg(1, ("setting savectx to xctx[0]: current saved context=%s, i=%d\n", savectx->current_win_path, i));
            }

            if(!is_in_fork_sch(save_xctx[i])) delete_schematic_data(1);
            else {
              resetwin(0, 1, 1, 0, 0);  /* delete preview pixmap, delete cairo surfaces */
              if(has_x) free_gc();
            }

            save_xctx[i] = NULL;
            if(has_x) {
              Tk_DestroyWindow(Tk_NameToWindow(interp, window_path, mainwindow));
              tclvareval("destroy ", toplevel, NULL);
            }
            if(toplevel) my_free(_ALLOC_ID_, &toplevel);
            /* delete Tcl context of deleted schematic window */
            tclvareval("delete_ctx ", window_path, NULL);
            (*window_count)--;
            if(has_x && *window_count == 0)
               tcleval(".menubar.view entryconfigure {Tabbed interface} -state normal");
          }
        }
      }
    }
    if(window_path) my_free(_ALLOC_ID_, &window_path);
    /* following 3 lines must be done also if windows not closed */
    xctx = savectx; /* restore previous schematic or main if old is destroyed */
    if(xctx->current_win_path)
      tclvareval("restore_ctx ", xctx->current_win_path, " ; housekeeping_ctx", NULL);
    set_modify(-1); /* sets window title */
  }
}

static void switch_window_info(int *window_count)
{
  int i;
  if(*window_count) {
    dbg(1, ("new_schematic() switch_window_info\n"));
    for(i = 0; i < MAX_NEW_WINDOWS; ++i) {
      if(save_xctx[i]) {
        info("i = %d xctx = %p  %s  current_win_path %s\n",
            i, save_xctx[i], save_xctx[i]->current_name, save_xctx[i]->current_win_path);
      }
    }
  }

}

static void destroy_all_tabs(int *window_count, int force)
{
  int i, res = 1;
  char *window_path = NULL;
  Xschem_ctx *savectx;
  savectx = xctx;
  if(*window_count) {
    int close;
    dbg(1, ("new_schematic() destroy_all_tabs\n"));
    dbg(1, ("destroy_all_tabs() before: savectx->sch[0]=%s\n", savectx->sch[0]));
    for(i = 1; i < MAX_NEW_WINDOWS; ++i) {
      if(save_xctx[i] && save_xctx[i]->current_win_path) {
        my_strdup2(_ALLOC_ID_, &window_path, save_xctx[i]->current_win_path);
      } else {
        my_strdup2(_ALLOC_ID_, &window_path, "");
      } 
      if(window_path[0]) {
        xctx = save_xctx[i];

        /* ask to save modified hierarchy schematics not displayed */
        if(tclgetboolvar("preserve_undo")) {
          res = save_undo_table(NULL, NULL, XASK_SAVE);
        }
        if(res == 0) {
          my_free(_ALLOC_ID_, &window_path);
          return;
        }

        close = 0;
        /* reset old focused window so callback() will force repaint on expose events */
        if(!force && xctx->modified && has_x) {
          tcleval("tk_messageBox -type okcancel  -parent [xschem get topwindow] -message \""
                  "[get_cell [xschem get schname] 0]"
                  ": UNSAVED data: want to exit?\"");
          if(strcmp(tclresult(),"ok")==0) close = 1;
        }
        else close = 1;
        Tcl_ResetResult(interp);
        if(close) {

          /* delete Tcl context of deleted schematic window */
          tclvareval("delete_ctx ", window_path, NULL);
          if(has_x) tclvareval("delete_tab ", window_path, NULL);
          /* set saved ctx to main window if previous is about to be destroyed */
          if(savectx == save_xctx[i]) savectx = save_xctx[0];

          if(!is_in_fork_sch(save_xctx[i])) delete_schematic_data(1);
          else {
            resetwin(0, 1, 1, 0, 0);  /* delete preview pixmap, delete cairo surfaces */
            if(has_x) free_gc();
          }

          save_xctx[i] = NULL;
          (*window_count)--;
          if(has_x && *window_count == 0) tcleval(".menubar.view entryconfigure {Tabbed interface} -state normal");
        }
      }
    }
    if(window_path) my_free(_ALLOC_ID_, &window_path);
    /* following 3 lines must be done also if windows not closed */
    dbg(1, ("destroy_all_tabs() after: savectx->sch[0]=%s\n", savectx->sch[0]));
    xctx = savectx; /* restore previous schematic or main if old is destroyed */
    if(xctx->current_win_path)
      tclvareval("restore_ctx ", xctx->current_win_path, " ; housekeeping_ctx", NULL);
    set_modify(-1); /* sets window title */
    draw();
  }
}

/* top_path is the path prefix of win_path:
 *
 *  win_path    top_path
 *    ".drw"       ""
 *    ".x1.drw"    ".x1"
 */
int new_schematic(const char *what, const char *win_path, const char *fname, int dr)
{
  int tabbed_interface;
  tabbed_interface = tclgetboolvar("tabbed_interface");
  dbg(1, ("new_schematic(): current_win_path=%s, what=%s, win_path=%s\n", xctx->current_win_path, what, win_path));
  if(!strcmp(what, "ntabs")) {
    return window_count;
  } else if(!strcmp(what, "create")) {
    if(!tabbed_interface) {
      create_new_window(&window_count, win_path, fname, dr);
    } else {
      create_new_tab(&window_count, win_path, fname, dr);
    }
  } else if(!strcmp(what, "destroy")) {
    if(!tabbed_interface) {
      destroy_window(&window_count, win_path);
    } else {
      destroy_tab(&window_count, win_path);
    }
  } else if(!strcmp(what, "destroy_all")) {
    if(!tabbed_interface) {
      destroy_all_windows(&window_count, (win_path && win_path[0]) ? 1 : 0);
    } else {
      destroy_all_tabs(&window_count, (win_path && win_path[0]) ? 1 : 0);
    }
  } else if(!strcmp(what, "switch")) {
    if(tabbed_interface) return switch_tab(&window_count, win_path, dr);
    else return switch_window(&window_count, win_path, 1);
  } else if(!strcmp(what, "switch_no_tcl_ctx") && !tabbed_interface) {
    switch_window(&window_count, win_path, 0);
  } else if(!strcmp(what, "info")) {
    switch_window_info(&window_count);
  }
  return window_count;
}

void change_linewidth(double w)
{
  int i, linew;
  /* choose line width automatically based on zoom */
  dbg(1, ("change_linewidth(): w = %g, win_path=%s lw=%g\n", w, xctx->current_win_path, xctx->lw));
  if(w<0. || xctx->lw == -1.0) {
    double cs = tclgetdoublevar("cadsnap");
    if(xctx->change_lw)  {
      xctx->lw=xctx->mooz * 0.09 * cs * (1.0 + MAJOR(xctx->min_lw, 1.0) / 4.0);
      if(xctx->lw > 100.) xctx->lw = 100.;
      xctx->cadhalfdotsize = CADHALFDOTSIZE * (cs < 20. ? cs : 20.) / 10.;
    }
  /* explicitly set line width */
  } else {
    xctx->min_lw = (int)w;
    xctx->lw=w;
  }
  linew = XLINEWIDTH(xctx->lw);
  if(has_x) {
    dbg(1, ("Line width = %d\n", linew));
    for(i=0;i<cadlayers; ++i) {
      XSetLineAttributes(display, xctx->gc[i], linew, LineSolid, LINECAP , LINEJOIN);
    }
    XSetLineAttributes (display, xctx->gctiled, linew, LineSolid, LINECAP , LINEJOIN);
  }
  if(!xctx->only_probes) {
    xctx->areax1 = -2*INT_LINE_W(xctx->lw);
    xctx->areay1 = -2*INT_LINE_W(xctx->lw);
    xctx->areax2 = xctx->xrect[0].width+2*INT_LINE_W(xctx->lw);
    xctx->areay2 = xctx->xrect[0].height+2*INT_LINE_W(xctx->lw);
    xctx->areaw = xctx->areax2-xctx->areax1;
    xctx->areah = xctx->areay2 - xctx->areay1;
  }
  #if HAS_CAIRO==1
  if(has_x) {
    cairo_set_line_width(xctx->cairo_ctx, linew);
    cairo_set_line_width(xctx->cairo_save_ctx, linew);
  }
  #endif
}

/* try to create a cairo context so we get better font metric calculation (text bbox)
 * what = 1: create
 * what = 0 : clear */
void create_memory_cairo_ctx(int what)
{
#if HAS_CAIRO==1
  enum { w = 200, h = 150};

  if(what && !xctx->cairo_ctx) {
    xctx->cairo_sfc = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    xctx->cairo_ctx = cairo_create(xctx->cairo_sfc);
  }

  if(!what && xctx->cairo_ctx ) {
    cairo_destroy(xctx->cairo_ctx);
    cairo_surface_destroy(xctx->cairo_sfc);
    xctx->cairo_ctx = NULL;
    xctx->cairo_sfc = NULL;
  }
#endif
}

/* clears and creates cairo_sfc, cairo_ctx, cairo_save_sfc, cairo_save_ctx
 * and sets some graphical attributes */
static void resetcairo(int create, int clear, int force_or_resize)
{
  #if HAS_CAIRO==1
  cairo_font_face_t *temp_font;
  dbg(1, ("resetcairo() %d, %d, %d\n", create, clear, force_or_resize));
  if(clear && force_or_resize) {
    /* xctx->cairo_save_sfc is based on pixmap and pixmaps are not resizeable, so on resize
     * we must destroy & recreate everything. xctx->cairo_sfc can be resized using cairo_*_surface_set_size
     * being based on window */
    cairo_destroy(xctx->cairo_save_ctx);
    cairo_surface_destroy(xctx->cairo_save_sfc);
    cairo_destroy(xctx->cairo_ctx);
    cairo_surface_destroy(xctx->cairo_sfc);
    xctx->cairo_save_ctx = NULL;
    xctx->cairo_ctx = NULL;
    xctx->cairo_save_sfc = NULL;
    xctx->cairo_sfc = NULL;
  }
  if(create && force_or_resize) {
    cairo_font_options_t *options;
    options = cairo_font_options_create();
    cairo_font_options_set_antialias(options, CAIRO_ANTIALIAS_FAST);
    cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_SLIGHT);
    /***** Create Cairo save buffer drawing area *****/
    #ifdef __unix__
    xctx->cairo_save_sfc = cairo_xlib_surface_create(display, xctx->save_pixmap,
         visual, xctx->xrect[0].width, xctx->xrect[0].height);
    dbg(1, ("resetcairo: create cairo_save_sfc: %d %d\n", xctx->xrect[0].width, xctx->xrect[0].height));
    #else
    xctx->cairo_save_sfc = cairo_win32_surface_create_with_dib(CAIRO_FORMAT_RGB24,
         xctx->xrect[0].width, xctx->xrect[0].height);
    #endif
    if(cairo_surface_status(xctx->cairo_save_sfc)!=CAIRO_STATUS_SUCCESS) {
      info("ERROR: invalid cairo xcb surface\n");
    }
    temp_font =
       cairo_toy_font_face_create(tclgetvar("cairo_font_name"), CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    xctx->cairo_save_ctx = cairo_create(xctx->cairo_save_sfc);
    cairo_set_antialias (xctx->cairo_save_ctx, CAIRO_ANTIALIAS_NONE);
    cairo_set_font_face(xctx->cairo_save_ctx, temp_font);
    cairo_set_font_size(xctx->cairo_save_ctx, 20);

    cairo_set_font_options(xctx->cairo_save_ctx, options);

    cairo_set_line_join(xctx->cairo_save_ctx, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(xctx->cairo_save_ctx, CAIRO_LINE_CAP_ROUND);
    /***** Create Cairo main drawing window structures *****/
    #ifdef __unix__
    xctx->cairo_sfc = cairo_xlib_surface_create(display, xctx->window, visual,
        xctx->xrect[0].width, xctx->xrect[0].height);
    #else
    xctx->cairo_sfc = cairo_win32_surface_create_with_dib(CAIRO_FORMAT_RGB24,
        xctx->xrect[0].width, xctx->xrect[0].height);
    #endif
    if(cairo_surface_status(xctx->cairo_sfc)!=CAIRO_STATUS_SUCCESS) {
      info("ERROR: invalid cairo surface\n");
    }
    xctx->cairo_ctx = cairo_create(xctx->cairo_sfc);
    cairo_set_antialias (xctx->cairo_ctx, CAIRO_ANTIALIAS_NONE);
    cairo_set_font_face(xctx->cairo_ctx, temp_font);
    cairo_set_font_size(xctx->cairo_ctx, 20);
    cairo_set_font_options(xctx->cairo_ctx, options);
    cairo_set_line_join(xctx->cairo_ctx, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(xctx->cairo_ctx, CAIRO_LINE_CAP_ROUND);
    cairo_font_face_destroy(temp_font);
    cairo_font_options_destroy(options);
    options = NULL;
  }
  #endif /* HAS_CAIRO */
}

/* w and h (if > 0 ) parameters force reset pixmap to w x h, regardless of window size */
void resetwin(int create_pixmap, int clear_pixmap, int force, int w, int h)
{
  unsigned int width = 0, height = 0;
  int status;
  if(has_x) {
    #ifndef __unix__
    HWND hwnd = Tk_GetHWND(xctx->window);
    RECT rct;
    #else
    XWindowAttributes wattr;
    #endif
    dbg(1, ("\nresetwin(): %s create=%d, clear=%d, force=%d, w=%d, h=%d\n",
            xctx->current_win_path, create_pixmap, clear_pixmap, force, w, h));
    if(w && h) {
      width = w;
      height = h;
      status = 1;
    } else {
      #ifdef __unix__
      status = XGetWindowAttributes(display, xctx->window, &wattr);
      if(status) {
        width = wattr.width;
        height = wattr.height;
      }
      #else
      status = GetWindowRect(hwnd, &rct);
      if(status) {
        width = rct.right - rct.left;
        height = rct.bottom - rct.top;
      }
      #endif
    }
    if(status) {
       dbg(1, ("resetwin(): win_path=%s\n", xctx->current_win_path));
       dbg(1, ("resetwin(): create_pixmap=%d, clear_pixmap=%d, force=%d, width=%d, height=%d, pending_fullzoom=%d\n",
           create_pixmap, clear_pixmap, force, width, height, xctx->pending_fullzoom));
      /* if(wattr.map_state==IsUnmapped) return; */
      xctx->areax2 = width + 2 * INT_LINE_W(xctx->lw);
      xctx->areay2 = height + 2 * INT_LINE_W(xctx->lw);
      xctx->areax1 = -2 * INT_LINE_W(xctx->lw);
      xctx->areay1 = -2 * INT_LINE_W(xctx->lw);
      xctx->areaw = xctx->areax2 - xctx->areax1;
      xctx->areah = xctx->areay2 - xctx->areay1;
      /* if no force avoid unnecessary work if no resize */
      if( force || width != xctx->xrect[0].width || height != xctx->xrect[0].height) {
        dbg(1, ("resetwin(): create: %d, clear: %d, force: %d, w=%d h=%d\n",
                create_pixmap, clear_pixmap, force, width, height));
        dbg(1, ("resetwin(): changing size\n\n"));
        xctx->xrect[0].x = 0;
        xctx->xrect[0].y = 0;
        xctx->xrect[0].width = (unsigned short) width;
        xctx->xrect[0].height = (unsigned short) height;
        if(clear_pixmap) {
          resetcairo(0, 1, 1); /* create, clear, force */
          #ifdef __unix__
          XFreePixmap(display,xctx->save_pixmap);
          #else
          Tk_FreePixmap(display, xctx->save_pixmap);
          #endif
          xctx->save_pixmap = 0;
          XFreeGC(display,xctx->gctiled);
        }
        if(create_pixmap) {
          XGCValues gcv;
          unsigned long gcvm;

          #ifdef __unix__
          xctx->save_pixmap = XCreatePixmap(display, xctx->window,
             xctx->xrect[0].width, xctx->xrect[0].height, screendepth);
          #else
          xctx->save_pixmap = Tk_GetPixmap(display, xctx->window,
             xctx->xrect[0].width, xctx->xrect[0].height, screendepth);
          #endif

          if(fix_broken_tiled_fill || !_unix) {
            gcv.function = GXnoop; /* disable all graphic operations with gctiled */
            gcvm = GCFunction;
            xctx->gctiled = XCreateGC(display,xctx->window, gcvm, &gcv); /* noop for gctiled */
            XSetFillStyle(display,xctx->gctiled,FillSolid);
          } else {
            xctx->gctiled = XCreateGC(display,xctx->window,0L, NULL);
            XSetTile(display,xctx->gctiled, xctx->save_pixmap);
            XSetFillStyle(display,xctx->gctiled,FillTiled);
          }

          /* whenever a pixmap is recreated all GC attributes must be reissued */
          resetcairo(1, 0, 1); /* create, clear, force */
          change_linewidth(-1.0);
        }
      }
    }
    if(xctx->pending_fullzoom > 0 && create_pixmap) {
      tcleval("winfo ismapped .");
      /* if window unmapped or size has not been set by wm (width == 1 // height == 1) do not
       * perform the pending full_zoom */
      if(tclresult()[0] == '1' && (width > 1 || height > 1) ) {
        dbg(1, ("resetwin(): window mapped, pending_fulzoom: doing zoom_full()\n"));
        zoom_full(1, 0, 1 + 2 * tclgetboolvar("zoom_full_center"), 0.97);
        xctx->pending_fullzoom--;
      }
    }
    dbg(1, ("resetwin(): Window reset\n"));
  } /* end if(has_x) */
  else {
    /* in memory cairo_ctx if not already created. For text_bbox() when no X */
    /* does something only if HAS_CAIRO is defined */
    if(clear_pixmap) create_memory_cairo_ctx(0);
    if(create_pixmap) create_memory_cairo_ctx(1);
  }
}

void tclmainloop(void)
{
  while(1) {
    Tcl_Channel inChannel = Tcl_GetStdChannel(TCL_STDIN);
    if (inChannel && Tcl_Eof(inChannel)) {
        Tcl_Exit(0);
    }
    Tcl_DoOneEvent(TCL_ALL_EVENTS);
  }
}

int Tcl_AppInit(Tcl_Interp *inter)
{
 char fname[PATH_MAX];
 const char *tmp_ptr;
 char *xschem_sharedir=NULL;
 char name[PATH_MAX]; /* overflow safe 20161122 */
 char tmp[2*PATH_MAX+100]; /* 20161122 overflow safe */
#ifndef __unix__
 char install_dir[PATH_MAX] = "";
#endif
 int i;
 double l_width;
 int change_lw;
 struct stat buf;
 int running_in_src_dir;
 int fs;

 char xschemtcl[PATH_MAX];
 char systemlib[PATH_MAX];
 char xschemexec[PATH_MAX];
#ifdef __unix__
 const char* home_buff;
 int found_sharedir = 0;
 char exe_path[PATH_MAX];
#endif
 eval_expr_init_table();
 /* get PWD and HOME */
 if(!getcwd(pwd_dir, PATH_MAX)) {
   info("Tcl_AppInit(): getcwd() failed\n");
 }
#ifdef __unix__
 if ((home_buff = getenv("HOME")) == NULL) {
   home_buff = getpwuid(getuid())->pw_dir;
 }
 my_strncpy(home_dir, home_buff, S(home_dir));
#else
  change_to_unix_fn(pwd_dir);
  char *home_buff = getenv("USERPROFILE");
  change_to_unix_fn(home_buff);
  my_strncpy(home_dir, home_buff, S(home_dir));
#endif
 /* set error and exit handlers */
 if(!interp) interp=inter;
 Tcl_Init(interp);
 if(has_x) {
   XSetErrorHandler(err);
   Tk_Init(interp);
   tclsetvar("has_x","1");
 }
 Tcl_CreateExitHandler(tclexit, 0);
#ifdef __unix__
 /* ROBUST XSCHEM_SHAREDIR DETECTION */

 /* Priority 1: XSCHEM_SHAREDIR environment variable */
 if((xschem_sharedir=getenv("XSCHEM_SHAREDIR")) != NULL && !stat(xschem_sharedir, &buf)) {
   tclsetvar("XSCHEM_SHAREDIR", xschem_sharedir);
   found_sharedir = 1;
   dbg(1, ("Using environment XSCHEM_SHAREDIR = %s\n", xschem_sharedir));
 }

 /* Priority 2: Executable-relative detection using argv[0] */
 if(!found_sharedir && xschem_executable) {
   /* Use argv[0] for C89 compatibility - more portable than /proc/self/exe */
   if(strchr(xschem_executable, '/')) {
     /* argv[0] contains a path */
     char *last_slash;
     if(xschem_executable[0] == '.' && xschem_executable[1] == '/') { /* './path/to/xschem' was called */
       my_strncpy(exe_path, xschem_executable + 2, sizeof(exe_path)); /* remove ./ */
     } else {
       my_strncpy(exe_path, xschem_executable, sizeof(exe_path));
     }
     last_slash = strrchr(exe_path, '/');
     if(last_slash) {
       *last_slash = '\0'; /* exe_path now contains directory */

       /* Convert relative path to absolute if needed */
       if(exe_path[0] != '/') { /* 'path/to/xschem' was called */
         char abs_path[PATH_MAX];
         my_snprintf(abs_path, sizeof(abs_path), "%s/%s", pwd_dir, exe_path);
         my_strncpy(exe_path, abs_path, sizeof(exe_path));
       }

       /* Check if running from source directory */
       my_snprintf(tmp, S(tmp), "%s/xschem.tcl", exe_path);
       if(!stat(tmp, &buf)) {
         my_snprintf(tmp, S(tmp), "%s/systemlib", exe_path);
         if(!stat(tmp, &buf)) {
           tclsetvar("XSCHEM_SHAREDIR", exe_path);
           found_sharedir = 1;
           dbg(1, ("Detected source XSCHEM_SHAREDIR = %s\n", exe_path));
         }
       }

       /* Check installed location (bin/../share/xschem) */
       if(!found_sharedir) {
         last_slash = strrchr(exe_path, '/');
         if(last_slash) {
           *last_slash = '\0'; /* go up one more level (path/to/bin -> path/to) */
         }
         my_snprintf(tmp, S(tmp), "%s/share/xschem/xschem.tcl", exe_path);
         if(!stat(tmp, &buf)) {
           my_snprintf(tmp, S(tmp), "%s/share/xschem/systemlib", exe_path);
           if(!stat(tmp, &buf)) {
             my_snprintf(tmp, S(tmp), "%s/share/xschem", exe_path);
             tclsetvar("XSCHEM_SHAREDIR", tmp);
             found_sharedir = 1;
             dbg(1, ("Detected installed XSCHEM_SHAREDIR = %s\n", tmp));
           }
         }
       }
     }
   }
 }

 /* Priority 3: Legacy current directory check */
 if(!found_sharedir && !stat("./xschem.tcl", &buf) && !stat("./systemlib", &buf) && !stat("./xschem", &buf)) {
    tclsetvar("XSCHEM_SHAREDIR",pwd_dir);
    found_sharedir = 1;
    dbg(1, ("Using current directory XSCHEM_SHAREDIR = %s\n", pwd_dir));
 }

 /* Priority 4: Compile-time fallback */
 if(!found_sharedir) {
   tclsetvar("XSCHEM_SHAREDIR", XSCHEM_SHAREDIR);
   dbg(1, ("Using compile-time XSCHEM_SHAREDIR = %s\n", XSCHEM_SHAREDIR));
 }

 /* build TCL XSCHEM_LIBRARY_PATH from const array of strings xschem_library_path */
 tcleval("set XSCHEM_LIBRARY_PATH {}");
 for(i = 0;; i++) {
   if(!xschem_library_path[i]) break;
   if(i) tcleval("append XSCHEM_LIBRARY_PATH :");
   tclvareval("append XSCHEM_LIBRARY_PATH ", xschem_library_path[i], NULL);
 }

 /* create user conf dir , remove ~ if present */
 /* escape special characters in regsub replacement string , like &, \0, ... */
 my_snprintf(tmp, S(tmp),
    "regsub {^~/} {%s} [string map [list \"\\\\\" \"\\\\\\\\\" \"&\" \"\\\\&\"] {%s/}]",
    USER_CONF_DIR, home_dir);
 tcleval(tmp);
 my_snprintf(user_conf_dir, S(user_conf_dir), "%s", tclresult());
 tclsetvar("USER_CONF_DIR", user_conf_dir);

 /* test if running xschem in src/ dir (usually for testing) */
 my_snprintf(xschemtcl, S(xschemtcl), "%s/%s", tclgetvar("XSCHEM_SHAREDIR"), "xschem.tcl");
 my_snprintf(systemlib, S(systemlib), "%s/%s", tclgetvar("XSCHEM_SHAREDIR"), "systemlib");
 my_snprintf(xschemexec, S(xschemexec), "%s/%s", tclgetvar("XSCHEM_SHAREDIR"), "xschem");
 running_in_src_dir = 0;
 if( !stat(xschemtcl, &buf) && !stat(systemlib, &buf) && !stat(xschemexec, &buf)) {
   running_in_src_dir = 1;

   /* set builtin library path if running in src/ */
   my_snprintf(tmp, S(tmp),
      "set XSCHEM_LIBRARY_PATH %s/xschem_library", user_conf_dir);
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/devices",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/examples",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/ngspice",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/ngspice_verilog_cosim",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/logic",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/xschem_simulator",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/generators",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/inst_sch_select",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/binto7seg",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/pcb",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/rom8k",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
   my_snprintf(tmp, S(tmp),
      "append XSCHEM_LIBRARY_PATH : [file dirname \"%s\"]/xschem_library/analyses",
       tclgetvar("XSCHEM_SHAREDIR"));
   tcleval(tmp);
 }
 tclsetintvar("running_in_src_dir", running_in_src_dir);
#else /* windows */
 char *up_hier=NULL, *win_xschem_library_path=NULL;
 #define WIN_XSCHEM_LIBRARY_PATH_NUM 12
 const char *WIN_XSCHEM_LIBRARY_PATH[WIN_XSCHEM_LIBRARY_PATH_NUM] = {
   /*1*/  "xschem_library",
   /*2*/  "xschem_library/devices",
   /*3*/  "examples",  /* See i==2 with WIN_XSCHEM_LIBRARY_PATH_NUM below */
   /*4*/  "ngspice",
   /*5*/  "ngspice_verilog_cosim",
   /*6*/  "logic",
   /*7*/  "xschem_simulator",
   /*8*/  "generators",
   /*9*/  "inst_sch_select",
   /*10*/  "binto7seg",
   /*11*/ "pcb",
   /*12*/ "rom8k" };
 GetModuleFileNameA(NULL, install_dir, MAX_PATH);
 change_to_unix_fn(install_dir);
 size_t dir_len=strlen(install_dir);
 if (dir_len>11)
   install_dir[dir_len-11] = '\0'; /* 11 = remove /xschem.exe */
 /* debugging in Visual Studio will not have bin */
 my_snprintf(tmp, S(tmp), "regexp {bin$} \"%s\"", install_dir);
 tcleval(tmp);
 running_in_src_dir = 0;
 if (atoi(tclresult()) == 0)
 {
   running_in_src_dir = 1; /* no bin, so it's running in Visual studio source directory*/
   my_strdup(_ALLOC_ID_, &up_hier, "../../..");
 }
 else my_strdup(_ALLOC_ID_, &up_hier, "../share/xschem");
 tclsetintvar("running_in_src_dir", running_in_src_dir);
 /* my_strcat(_ALLOC_ID_, &win_xschem_library_path, "."); */
 for (i = 0; i < WIN_XSCHEM_LIBRARY_PATH_NUM; ++i) {
   if (i==2)
   {
     my_free(_ALLOC_ID_, &up_hier);
     if (running_in_src_dir==0)
       my_strdup(_ALLOC_ID_, &up_hier, "../share/doc/xschem");
     else
       my_strdup(_ALLOC_ID_, &up_hier, "../../../xschem_library");
   }
   my_snprintf(tmp, S(tmp),"%s/%s/%s", install_dir, up_hier, WIN_XSCHEM_LIBRARY_PATH[i]);
   if (i > 0) my_strcat(_ALLOC_ID_, &win_xschem_library_path, "\;");
   my_strcat(_ALLOC_ID_, &win_xschem_library_path, tmp);
 }
 my_snprintf(tmp, S(tmp), "set tmp2 {%s}; "
   "while {[regsub {([^/]*\\.*[^./]+[^/]*)/\\.\\./?} $tmp2 {} tmp2]} {}; ", win_xschem_library_path);
 const char *result2 = tcleval(tmp);
 const char *win_xschem_library_path_clean = tclgetvar("tmp2");
 tclsetvar("XSCHEM_LIBRARY_PATH", win_xschem_library_path_clean);
 my_free(_ALLOC_ID_, &win_xschem_library_path);
 my_free(_ALLOC_ID_, &up_hier);
 if ((xschem_sharedir=getenv("XSCHEM_SHAREDIR")) != NULL) {
   if (!stat(xschem_sharedir, &buf)) {
     tclsetvar("XSCHEM_SHAREDIR", xschem_sharedir);
   }
 }
 else {
   if (running_in_src_dir==1) {
     /* pwd_dir can be working directory specified as "Working Directory" in settings */
     my_snprintf(tmp, S(tmp), "%s/../../../src", install_dir);
   }
   else {
     my_snprintf(tmp, S(tmp), "%s/../share/xschem", install_dir);
   }
   tclsetvar("XSCHEM_SHAREDIR", tmp);
 }
 /* create user conf dir */
 my_snprintf(user_conf_dir, S(user_conf_dir), "%s/xschem", home_dir); /* create user_conf root directory first */
 if (stat(user_conf_dir, &buf)) {
   if (!mkdir(user_conf_dir, 0700)) {
     dbg(1, ("Tcl_AppInit(): created root directory to setup and create for user conf dir: %s\n", user_conf_dir));
   }
   else {
     info("Tcl_AppInit(): failure creating %s\n", user_conf_dir);
     Tcl_Exit(EXIT_FAILURE);
   }
 }
 my_snprintf(user_conf_dir, S(user_conf_dir), "%s/xschem/%s", home_dir, USER_CONF_DIR);
 tclsetvar("USER_CONF_DIR", user_conf_dir);
#endif

 /* create USER_CONF_DIR if it was not installed, also populate it with template xschemrc */
 if(stat(user_conf_dir, &buf)) {
   if(!mkdir(user_conf_dir, 0700)) {
     char srcfile[PATH_MAX];
     char dstfile[PATH_MAX];
     my_snprintf(dstfile, S(dstfile), "%s/xschemrc", user_conf_dir);
     my_snprintf(srcfile, S(srcfile), "%s/xschemrc", tclgetvar("XSCHEM_SHAREDIR"));
     tclvareval("file copy {", srcfile, "} {", dstfile, "}", NULL);
     info("Created %s dir with template xschemrc\n", user_conf_dir);
   } else {
    info("Tcl_AppInit(): failure creating %s\n", user_conf_dir);
    Tcl_Exit(EXIT_FAILURE);
   }

 }
 info("Using run time directory XSCHEM_SHAREDIR = %s\n", tclgetvar("XSCHEM_SHAREDIR"));
 /* Execute tcl script given on command line with --preinit, before sourcing xschemrc */
 if(cli_opt_preinit_command) {
   tcleval(cli_opt_preinit_command);
 }

 /*                         */
 /*    SOURCE xschemrc file */
 /*                         */
 if(cli_opt_load_initfile) {
   /* get systemwide xschemrc ... */
   if(tclgetvar("XSCHEM_SHAREDIR")) {
     #ifndef __unix__
     if (running_in_src_dir == 1) {
       my_snprintf(name, S(name), "%s/../../XSchemWix/xschemrc", install_dir);
       if (!stat(name, &buf)) {
         info("Sourcing %s init file\n", name);
         source_tcl_file(name);
       }
     }
     else {
       my_snprintf(name, S(name), "%s/xschemrc", tclgetvar("XSCHEM_SHAREDIR"));
       if (!stat(name, &buf)) {
         info("Tcl_AppInit(): sourcing %s\n", name);
         source_tcl_file(name);
       }
     }
     #else
     my_snprintf(name, S(name), "%s/xschemrc",tclgetvar("XSCHEM_SHAREDIR"));
     if(!stat(name, &buf)) {
       info("Sourcing %s init file\n", name);
       source_tcl_file(name);
     }
     #endif
   }
   /* get xschemrc given om cmdline */
   if(cli_opt_rcfile[0]) {
     my_snprintf(name, S(name), cli_opt_rcfile);
     if(stat(name, &buf) ) {
       /* cli_opt_rcfile given on cmdline is not existing */
       info("Tcl_AppInit() err 2: cannot find %s\n", name);
       Tcl_ResetResult(interp);
       Tcl_Exit(EXIT_FAILURE);
       return TCL_ERROR;
     }
     else {
       info("Sourcing %s init file\n", name);
       source_tcl_file(name);
     }
   }
   else {
     /* source xschemrc in present directory if existing ... */
     if(!running_in_src_dir) {
       my_snprintf(name, S(name), "%s/xschemrc",pwd_dir);
       if(!stat(name, &buf)) {
         info("Sourcing %s init file\n", name);
         source_tcl_file(name);
       } else {
         /* ... or look for (user_conf_dir)/xschemrc */
         my_snprintf(name, S(name), "%s/xschemrc", user_conf_dir);
         if(!stat(name, &buf)) {
           info("Sourcing %s init file\n", name);
           source_tcl_file(name);
         }
       }
     }
   }
 }
 /* END SOURCING xschemrc */


 /* test again if running xschem in src/ dir after xschemrc settings */
 my_snprintf(xschemtcl, S(xschemtcl), "%s/%s", tclgetvar("XSCHEM_SHAREDIR"), "xschem.tcl");
 my_snprintf(systemlib, S(systemlib), "%s/%s", tclgetvar("XSCHEM_SHAREDIR"), "systemlib");
 my_snprintf(xschemexec, S(xschemexec), "%s/%s", tclgetvar("XSCHEM_SHAREDIR"), "xschem");
 running_in_src_dir = 0;
 if( !stat(xschemtcl, &buf) && !stat(systemlib, &buf) && !stat(xschemexec, &buf)) {
   running_in_src_dir = 1;
 }
 tclsetintvar("running_in_src_dir", running_in_src_dir);

 if(!sel_file[0]) {
   my_snprintf(sel_file, S(sel_file), "%s/%s", user_conf_dir, ".selection.sch");
 }

 if(!clip_file[0]) {
   my_snprintf(clip_file, S(clip_file), "%s/%s", user_conf_dir, ".clipboard.sch");
 }

 if(rainbow_colors) tclsetvar("rainbow_colors","1");

 /*                               */
 /*  START LOOKING FOR xschem.tcl */
 /*                               */
 if(!tclgetvar("XSCHEM_SHAREDIR")) {
   info("Tcl_AppInit() err 3: cannot find xschem.tcl\n");
   if(has_x) {
     tcleval( "wm withdraw .");
     tcleval(
       "tk_messageBox -icon error -type ok -message \"Tcl_AppInit() err 3: xschem.tcl not found, "
       "you are probably missing XSCHEM_SHAREDIR\"");
   }
   Tcl_ResetResult(interp);
   Tcl_AppendResult(interp, "Tcl_AppInit() err 3: xschem.tcl not found, "
                            "you are probably missing XSCHEM_SHAREDIR",NULL);
   Tcl_Exit(EXIT_FAILURE);
   return TCL_ERROR;
 }
 /*  END LOOKING FOR xschem.tcl   */

 dbg(1, ("Tcl_AppInit(): XSCHEM_SHAREDIR=%s  XSCHEM_LIBRARY_PATH=%s\n",
       tclgetvar("XSCHEM_SHAREDIR"),
       tclgetvar("XSCHEM_LIBRARY_PATH") ? tclgetvar("XSCHEM_LIBRARY_PATH") : "<NULL>"
 ));
 dbg(1, ("Tcl_AppInit(): done step a of xinit()\n"));

 /*                                */
 /* CREATE XSCHEM 'xschem' COMMAND */
 /*                                */
 Tcl_CreateCommand(interp, "xschem",   (myproc *) xschem, NULL, NULL);

 dbg(1, ("Tcl_AppInit(): done step a1 of xinit()\n"));


 /* Execute tcl script given on command line with --tcl */
 if(cli_opt_tcl_command) {
   tcleval(cli_opt_tcl_command);
 }
 /* set tcp port given in cmdline if any */
 if(tcp_port > 0) {
   if(tcp_port < 1024) info("please use port numbers >=1024 on command line\n");
   else {
     my_snprintf(name, S(name), "set xschem_listen_port %d", tcp_port);
     tcleval(name);
   }
 }

 if(debug_var==-10) debug_var=0;
 /*                                */
 /*  EXECUTE xschem.tcl            */
 /*                                */
 my_snprintf(name, S(name), "%s/%s", tclgetvar("XSCHEM_SHAREDIR"), "xschem.tcl");
 if(stat(name, &buf) ) {
   info("Tcl_AppInit() err 4: cannot find %s\n", name);
   if(has_x) {
     tcleval( "wm withdraw .");
     tcleval(
       "tk_messageBox -icon error -type ok -message \"Tcl_AppInit() err 4: xschem.tcl not found, "
         "installation problem or undefined  XSCHEM_SHAREDIR\"");
   }
   Tcl_ResetResult(interp);
   Tcl_AppendResult(interp, "Tcl_AppInit() err 4: xschem.tcl not found, "
                            "you are probably missing XSCHEM_SHAREDIR\n",NULL);
   Tcl_Exit(EXIT_FAILURE);
   return TCL_ERROR;
 }
 dbg(1, ("Tcl_AppInit(): sourcing %s\n", name));
 source_tcl_file(name);
 dbg(1, ("Tcl_AppInit(): done executing xschem.tcl\n"));
 /*                                */
 /*  END EXECUTE xschem.tcl        */
 /*                                */

 my_strdup2(_ALLOC_ID_, &old_win_path, ".drw");

 /* resolve absolute pathname of xschem (argv[0]) for future usage */
 my_strdup(_ALLOC_ID_, &xschem_executable, get_file_path(xschem_executable));
 dbg(1, ("Tcl_AppInit(): resolved xschem_executable=%s\n", xschem_executable));

 /* get xschem globals from tcl variables set in xschemrc/xschem.tcl */
 cairo_font_line_spacing = tclgetdoublevar("cairo_font_line_spacing");

 if(color_ps==-1)
   color_ps=tclgetboolvar("color_ps");
 else  {
   tclsetboolvar("color_ps", color_ps);
 }
 l_width=tclgetdoublevar("line_width");
 change_lw=tclgetboolvar("change_lw");
 cadlayers=tclgetintvar("cadlayers");
 fix_broken_tiled_fill = tclgetboolvar("fix_broken_tiled_fill");
 fix_mouse_coord = tclgetboolvar("fix_mouse_coord");
 my_snprintf(tmp, S(tmp), "%.16g",CADGRID);
 tclvareval("set_ne cadgrid ", tmp, NULL);
 my_snprintf(tmp, S(tmp), "%.16g",CADSNAP);
 tclvareval("set_ne cadsnap ", tmp, NULL);
 cairo_vert_correct = tclgetdoublevar("cairo_vert_correct");
 nocairo_vert_correct = tclgetdoublevar("nocairo_vert_correct");
 cairo_font_scale = tclgetdoublevar("cairo_font_scale");

 /*                             */
 /*  [m]allocate dynamic memory */
 /*                             */
 alloc_xschem_data("", ".drw");

 /* create /tmp/xschem_web_xxx directory for remote objects */
 tmp_ptr = create_tmpdir("xschem_web_", "");
 if(!tmp_ptr) {
   info("xinit(): problems creating /tmp/xschem_web_xxxx dir\n");
 } else {
   my_strncpy(xschem_web_dirname, tmp_ptr, S(xschem_web_dirname));
 }

 /* initialize current schematic name to empty string to avoid gazillion checks in the code for NULL */
 my_strdup2(_ALLOC_ID_, &xctx->sch[xctx->currsch], "");

 xctx->crosshair_layer = tclgetintvar("crosshair_layer");
 if(xctx->crosshair_layer < 0 ) xctx->crosshair_layer = 2;
 if(xctx->crosshair_layer >= cadlayers ) xctx->crosshair_layer = 2;

 /* global context / graphic preferences/settings */
 pixdata=my_calloc(_ALLOC_ID_, cadlayers, sizeof(char*));
 for(i=0;i<cadlayers; ++i)
 {
   pixdata[i]=my_calloc(_ALLOC_ID_, 32, sizeof(char));
 }
 if(has_x) pixmap=my_calloc(_ALLOC_ID_, cadlayers, sizeof(Pixmap));

 my_strncpy(xctx->plotfile, cli_opt_plotfile, S(xctx->plotfile));
 xctx->draw_window = tclgetintvar("draw_window");
 xctx->only_probes = tclgetintvar("only_probes");
 xctx->intuitive_interface = tclgetboolvar("intuitive_interface");

 /* set global variables fetching data from tcl code */

 /* if lvs_netlist is set also use lvs_format for devices netlisting rule if existing */
 if(tclgetboolvar("lvs_netlist"))  my_strdup(_ALLOC_ID_, &xctx->format, "lvs_format");
 else my_strdup(_ALLOC_ID_, &xctx->format, NULL);

 if(cli_opt_netlist_type) {
   xctx->netlist_type = cli_opt_netlist_type;
   set_tcl_netlist_type(xctx);
 } else {
   const char *n;
   n = tclgetvar("netlist_type");
   if(!strcmp(n, "spice")) xctx->netlist_type = CAD_SPICE_NETLIST;
   else if(!strcmp(n, "vhdl")) xctx->netlist_type = CAD_VHDL_NETLIST;
   else if(!strcmp(n, "verilog")) xctx->netlist_type = CAD_VERILOG_NETLIST;
   else if(!strcmp(n, "spectre")) xctx->netlist_type = CAD_SPECTRE_NETLIST;
   else if(!strcmp(n, "tedax")) xctx->netlist_type = CAD_TEDAX_NETLIST;
   else if(!strcmp(n, "symbol")) xctx->netlist_type = CAD_SYMBOL_ATTRS;
 }
 init_pixdata();/* populate xctx->fill_type array that is used in create_gc() to set fill styles */
 init_color_array(0.0, 0.0);
 my_snprintf(tmp, S(tmp), "%d",debug_var);
 tclsetvar("debug_var",tmp );
 tclsetvar("menu_debug_var",debug_var ? "1" : "0" );
 if(cli_opt_flat_netlist) {
   tclsetvar("flat_netlist","1");
 }
 /* clip area extends 1 pixel beyond physical xctx->window area */
 /* to avoid drawing clipped rectangle borders at xctx->window edges */
 xctx->areaw = (short unsigned int) tclgetintvar("canvas_width") + 4 * INT_LINE_W(xctx->lw);
 xctx->areah = (short unsigned int) tclgetintvar("canvas_height") + 4 * INT_LINE_W(xctx->lw);
 xctx->areax1 = -2*INT_LINE_W(xctx->lw);
 xctx->areay1 = -2*INT_LINE_W(xctx->lw);
 xctx->areax2 = xctx->areaw-2*INT_LINE_W(xctx->lw);
 xctx->areay2 = xctx->areah-2*INT_LINE_W(xctx->lw);
 xctx->xrect[0].x = 0;
 xctx->xrect[0].y = 0;
 xctx->xrect[0].width = (short unsigned int) tclgetintvar("canvas_width");
 xctx->xrect[0].height = (short unsigned int) tclgetintvar("canvas_height");


 my_strncpy(xctx->file_version, XSCHEM_FILE_VERSION, S(xctx->file_version));
 /* compile_font() needs enabled layers, these are set after xschem.tcl loading completed
  * so we temporarily enable all them here */
 for(i = 0; i < cadlayers; ++i) xctx->enable_layer[i] = 1;
 compile_font();
 /* restore current dir after loading font */
 if(getenv("PWD")) {
   /* $env(PWD) better than pwd_dir as it does not dereference symlinks */
   my_strncpy(xctx->current_dirname, getenv("PWD"), S(xctx->current_dirname));
 } else {
   my_strncpy(xctx->current_dirname, pwd_dir, S(xctx->current_dirname));
 }


 /*                      */
 /*  X INITIALIZATION    */
 /*                      */
 if( has_x ) {
    mainwindow=Tk_MainWindow(interp);
    if(!mainwindow) {
       info("Tcl_AppInit() err 6: Tk_MainWindow returned NULL...\n");
       return TCL_ERROR;
    }
    display = Tk_Display(mainwindow);

    #if 0
    #ifdef HAS_XCB
    xcb_conn = XGetXCBConnection(display);
    #endif
    #endif

    tkwindow = Tk_NameToWindow(interp, ".drw", mainwindow);
    Tk_MakeWindowExist(tkwindow);
    xctx->window = Tk_WindowId(tkwindow);
    topwindow = Tk_WindowId(mainwindow);

    dbg(1, ("Tcl_AppInit(): drawing window ID=0x%lx\n",xctx->window));
    dbg(1, ("Tcl_AppInit(): top window ID=0x%lx\n",topwindow));
    dbg(1, ("Tcl_AppInit(): done tkinit()\n"));

    screen_number = Tk_ScreenNumber(mainwindow);
    colormap = Tk_Colormap(mainwindow);
    screendepth = Tk_Depth(mainwindow);
    dbg(1, ("Tcl_AppInit(): screen depth: %d\n",screendepth));
    visual = Tk_Visual(mainwindow);

    /*
    if (!XMatchVisualInfo(
        display, XDefaultScreen(display), 24, TrueColor, &vinfo)
    ) return info("no 32 bit visual\n");
    visual = vinfo.visual;
    */
    dbg(1, ("Tcl_AppInit(): done step b of xinit()\n"));

    create_gc();

    dbg(1, ("Tcl_AppInit(): done step c of xinit()\n"));
    if(build_colors(0.0, 0.0)) exit(1);
    dbg(1, ("Tcl_AppInit(): done step e of xinit()\n"));
    /* xctx->save_pixmap must be created as resetwin() frees it before recreating with new size. */
  }
  resetwin(1, 0, 1, 0, 0);
  if(has_x) {
    #if HAS_CAIRO==1
    /* load font from tcl 20171112 */
    tclsetvar("has_cairo","1");
    #endif
    xctx->min_lw = (int)l_width;
    xctx->change_lw = change_lw;
    if(xctx->change_lw) l_width = -1.0;
    change_linewidth(l_width);
    dbg(1, ("Tcl_AppInit(): done xinit()\n"));
    /* Set backing store window attribute */
    winattr.backing_store = WhenMapped;
    /* winattr.backing_store = NotUseful; */
    Tk_ChangeWindowAttributes(tkwindow, CWBackingStore, &winattr);

    dbg(1, ("Tcl_AppInit(): sizeof xInstance=%lu , sizeof xSymbol=%lu\n",
             (unsigned long) sizeof(xInstance),(unsigned long) sizeof(xSymbol)));

#ifdef __unix__
    dbg(1, ("Tcl_AppInit(): xserver max request size: %d\n",
                             (int)XMaxRequestSize(display)));
#else
    dbg(1, ("Tcl_AppInit(): xserver max request size:\n"));
#endif

    set_snap(0); /* set default value specified in xschemrc as 'snap' else CADSNAP */
    set_grid(0); /* set default value specified in xschemrc as 'grid' else CADGRID */
 } /* if(has_x) */
 dbg(1, ("Tcl_AppInit(): done X init\n"));

/* pass to tcl values of Alt, Shift, COntrol key masks so bind Alt-KeyPress events will work for windows */
#ifndef __unix__
 my_snprintf(tmp, S(tmp), "%d", Mod4Mask);
 tclsetvar("Mod4Mask", tmp);
 my_snprintf(tmp, S(tmp), "%d", Mod1Mask);
 tclsetvar("Mod1Mask", tmp);
 my_snprintf(tmp, S(tmp), "%d", ShiftMask);
 tclsetvar("ShiftMask", tmp);
 my_snprintf(tmp, S(tmp), "%d", ControlMask);
 tclsetvar("ControlMask", tmp);
#endif

 /*  END X INITIALIZATION */
 init_done=1;  /* 20171008 moved before option processing, otherwise xwin_exit will not be invoked */
               /* leaving undo buffer and other garbage around. */
 /*                                                                                  */
 /* Completing tk windows creation (see xschem.tcl, pack_widgets) and event binding */
 /* *AFTER* X initialization done                                                    */
 /*                                                                                  */
 if(has_x) {
   tclsetintvar("tctx::max_new_windows", MAX_NEW_WINDOWS);
   tcleval("pack_widgets");
 }

 fs=tclgetintvar("fullscreen");
 if(fs) {
   tclsetvar("fullscreen", "0");
   tcleval("update");
   toggle_fullscreen(".drw");
 }

 if(tclgetboolvar("case_insensitive")) {
   xctx->case_insensitive = 1;
   xctx->x_strcmp = my_strcasecmp;
 }

 if(tclgetboolvar("show_hidden_texts")) {
   xctx->show_hidden_texts = 1;
 }

 /*                                */
 /*  START PROCESSING USER OPTIONS */
 /*                                */

 /* set netlist filename. Set also netlist_dir if a path is given */
 if(cli_opt_initial_netlist_name[0]) {
   my_strncpy(xctx->netlist_name, cli_opt_initial_netlist_name, S(cli_opt_initial_netlist_name));
   #ifdef __unix__
   if(strchr(xctx->netlist_name, '/')) {
     tclvareval("file dirname ", xctx->netlist_name, NULL);
     tclsetvar("netlist_dir", tclresult());
   }
   #endif
 }
 /* set tcl netlist_dir if netlist_dir given on cmdline */
 if(cli_opt_netlist_dir[0]) tclsetvar("netlist_dir", cli_opt_netlist_dir);
 enable_layers();
 /* prefer using env(PWD) if existing since it does not dereference symlinks */
 if(tcleval("info exists env(PWD)")[0] == '1') {
   my_snprintf(pwd_dir, S(pwd_dir), "%s", tclgetvar("env(PWD)"));
 }

 if(cli_opt_diff[0]) {
   my_strncpy(xctx->sch_to_compare, abs_sym_path(cli_opt_diff, ""), S(xctx->sch_to_compare));
   tclsetvar("compare_sch", "1");
 }

 /* must be before source_user_tcl_files, so event bindings defined there
  * will be correctly appended to default bindings */
 tcleval("set_bindings .drw");

 /*                                    */
 /* SOURCE XSCHEMRC SUPPLIED TCL FILES */
 /*                                    */
 tcleval("source_user_tcl_files");

 /*                                                                          */
 /* Execute tcl commands given in tcl variable postinit_commands if existing */
 /*                                                                          */
 tcleval("eval_postinit_commands");

 if(cli_opt_lastclosed) {
    my_strncpy(cli_opt_filename, tcleval("get_lastclosed"), S(cli_opt_filename));
 }

 if(cli_opt_lastopened) {
    my_strncpy(cli_opt_filename, tcleval("get_lastopened"), S(cli_opt_filename));
 }

 if(cli_opt_filename[0]) {
    int file_loaded = 1;
   /* check if local_netlist_dir is set and set netlist_dir accordingly
    * following call is needed since load_schematic() may be called with
    * reset_undo=0 and will not call set_netlist_dir */
   set_netlist_dir(2, NULL);
   #ifdef __unix__
   if(is_from_web(cli_opt_filename)) {
     my_snprintf(fname, S(fname), "%s", cli_opt_filename);
   } else if(cli_opt_filename[0] == '~' && cli_opt_filename[1] == '/') {
     my_snprintf(fname, S(fname), "%s%s", home_dir, cli_opt_filename + 1);
   } else if(cli_opt_filename[0] == '.' && cli_opt_filename[1] == '/') {
     my_snprintf(fname, S(fname), "%s%s", pwd_dir, cli_opt_filename + 1);
   } else {
     my_snprintf(fname, S(fname), "%s", abs_sym_path(cli_opt_filename, ""));
   }
   #else
   my_strncpy(fname, abs_sym_path(cli_opt_filename, ""), S(fname));
   #endif
   dbg(1, ("Tcl_AppInit(): cli_opt_filename %s given, removing symbols\n", cli_opt_filename));
   remove_symbols();
   /* if cli_opt_do_netlist=1 call load_schematic with 'reset_undo=0' avoiding call
      to tcl is_xschem_file that could change xctx->netlist_type to symbol */
   file_loaded = load_schematic(1, fname, cli_opt_do_netlist ? 0x19 : 1, 1);
   if(!has_x || cli_opt_do_print || cli_opt_do_netlist) if(!file_loaded) tcleval("exit 1");
   if(cli_opt_do_netlist) set_modify(-1); /* set tab/window title */
   tclvareval("update_recent_file {", fname, "}", NULL);
 } else /* if(!cli_opt_filename[0]) */
 {
   char *tmp;
   int file_loaded = 1;
   tmp = (char *) tclgetvar("XSCHEM_START_WINDOW");
   #ifndef __unix__
   change_to_unix_fn(tmp);
   #endif
   dbg(1, ("Tcl_AppInit(): tmp=%s\n", tmp? tmp: "<NULL>"));
   my_strncpy(fname, abs_sym_path(tmp, ""), S(fname));
    /* if cli_opt_do_netlist=1 call load_schematic with 'reset_undo=0' avoiding call
       to tcl is_xschem_file that could change xctx->netlist_type to symbol */
   file_loaded = load_schematic(1, fname, cli_opt_do_netlist ? 0x19 : 1, 1);
   if(!file_loaded) tcleval("exit 1");
   if(cli_opt_do_netlist) set_modify(-1); /* set tab/window title */
 }
 xctx->pending_fullzoom=1;
 /* necessary if the dialog to allow tcl scripts in schematics is shown. 
  * the dialog sets semaphore to 3 to avoid nested calls, so some ConfigureNotify events and resetwindow 
  * calls are lost */
 resetwin(1, 1, 1, 0, 0);
 if(has_x) tclvareval("set_geom . [xschem get current_name]", NULL);

 if(cli_opt_do_netlist) {
   if(!cli_opt_filename[0]) {
     info("xschem: cant do a netlist without a filename\n");
     tcleval("exit 1");
   }
   if(set_netlist_dir(0, NULL)) { /* necessary to create netlist dir if not existing */
     if(tclgetboolvar("flat_netlist")) dbg(1, ("xschem: flat netlist requested\n"));
     if(xctx->netlist_type == CAD_SPICE_NETLIST)
       global_spice_netlist(1, 1);                  /* 1 means global netlist */
     else if(xctx->netlist_type == CAD_VHDL_NETLIST)
       global_vhdl_netlist(1, 1);                   /* 1 means global netlist */
     else if(xctx->netlist_type == CAD_VERILOG_NETLIST)
       global_verilog_netlist(1, 1);                /* 1 means global netlist */
     else if(xctx->netlist_type == CAD_SPECTRE_NETLIST)
       global_spectre_netlist(1, 1);                /* 1 means global netlist */
     else if(xctx->netlist_type == CAD_TEDAX_NETLIST)
       global_tedax_netlist(1, 1);                  /* 1 means global netlist */
   } else {
    info("xschem: please set netlist_dir in xschemrc\n");
   }
 }
 if(cli_opt_do_print) {
   if(!cli_opt_filename[0]) {
     info("xschem: can't do a print without a filename\n");
     tcleval("exit 1");
   }
   if(cli_opt_do_print==1) {

     xctx->xrect[0].x = 0;
     xctx->xrect[0].y = 0;
     xctx->xrect[0].width = 842;
     xctx->xrect[0].height = 595;
     xctx->areax2 = 842+2;
     xctx->areay2 = 595+2;
     xctx->areax1 = -2;
     xctx->areay1 = -2;
     xctx->areaw = xctx->areax2-xctx->areax1;
     xctx->areah = xctx->areay2-xctx->areay1;
     zoom_full(0, 0, 2 * tclgetboolvar("zoom_full_center"), 0.97);
     ps_draw(7, 0, 0);
   } else if(cli_opt_do_print == 2) {
     if(!has_x) {
       info("xschem: can not do a png export if no X11 present / Xserver running (check if DISPLAY set).\n");
     } else {
       tcleval("if {![winfo ismapped .drw]} {tkwait visibility .drw}");
       print_image();
     }
   }
   else {
     /* tcleval("if {![winfo ismapped .drw]} {tkwait visibility .drw}"); */
     if(!has_x) {
       int flags = 1;
       if(tclgetboolvar("zoom_full_center")) flags |= 2;
       zoom_full(0, 0, flags, 0.97);
     }
     svg_draw();
   }
 }

 if(cli_opt_do_simulation) {
   if(!cli_opt_filename[0]) {
     info("xschem: can't do a simulation without a filename\n");
     tcleval("exit 1");
   }
   tcleval( "simulate");
 }

 if(cli_opt_do_waves) {
   if(!cli_opt_filename[0]) {
     info("xschem: can't show simulation waves without a filename\n");
     tcleval("exit 1");
   }
   tcleval( "waves \"[xschem get current_name]\"");
 }

 /*                                    */
 /* SOURCE SUPPLIED TCL FILES          */
 /* to be executed on any new window   */
 /* creation                           */
 /*                                    */
 tcleval("update; eval_user_startup_commands");

 /* set icon */
 if(has_x) windowid(".");

 /* source tcl file given on command line with --script */
 if(cli_opt_tcl_script[0]) {
   /* can not use tclvareval() here because if script contains 'exit'
    * program terminates before tclvareval() has a chance to cleanup
    * its dynamically allocated string
    */
   dbg(1, ("executing --script file : %s\n",  cli_opt_tcl_script));
   tcleval("update");
   source_tcl_file(cli_opt_tcl_script);
 }

 /* load additional files */
 if(cli_opt_lastopened || cli_opt_lastclosed) i = 1;
 else i = 2;
 for(; i < cli_opt_argc; ++i) {
   tclvareval("xschem load_new_window ",  cli_opt_argv[i], NULL);
 }

 /* Execute tcl script given on command line with --command */
 if(cli_opt_tcl_post_command) {
   tcleval(cli_opt_tcl_post_command);
 }

 if(cli_opt_quit) {
   char s[40];
   my_snprintf(s, S(s), "exit %d", exit_code);
   tcleval(s);
 }


 /* */
 /*  END PROCESSING USER OPTIONS */
 /* */


 if(tclgetboolvar("use_tclreadline") && !cli_opt_detach && !cli_opt_no_readline) {
   tcleval( "if {![catch {package require tclreadline}] && [info exists tcl_interactive] && $tcl_interactive} "
    "{"
      "::tclreadline::readline builtincompleter 0; "
      "::tclreadline::readline customcompleter completer; "
      "::tclreadline::Loop"
    "}"
   );
 }
 /* set up a tcl event handler to serve events (tcp connections) if no other
  * event queue is running (no tk event queue, no tclreadline event loop)
  * otherwise you have to manually call a vwait or update command to let
  * tcp callbacks respond */
 if(!has_x) Tcl_SetMainLoop(tclmainloop);
 dbg(1, ("Tcl_AppInit(): returning TCL_OK\n"));
 return TCL_OK;
}



