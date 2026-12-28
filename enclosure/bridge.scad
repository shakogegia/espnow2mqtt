// A case for the espnow2mqtt bridge, for any ESP32 board with a USB port at
// one end. Two parts that snap together: no screws, no glue, no supports.
//
// Open this file in OpenSCAD, pick your board under "Board" and export
// "base" and "lid" as STL. Boards that look the same often differ by a
// millimeter, so measure yours first. If it differs, pick "custom".

/* [Board] */
board = "c3_supermini"; // [c3_supermini:ESP32-C3 SuperMini, xiao:Seeed XIAO ESP32, devkitc_v4:ESP32-DevKitC V4, devkit_v1:ESP32 DevKit V1 with 30 pins, s3_devkitc:ESP32-S3-DevKitC-1, custom:Custom]
// Are pin headers soldered to the bottom of the board?
headers = "auto"; // [auto:Usual for this board, yes:Yes, no:No]

/* [External antenna] */
// Make a hole for the antenna's connector, and room for its cable
antenna = "no"; // [no:No, yes:Yes - SMA or RP-SMA]
// A flat foot below the antenna, so that a light case doesn't tip over
foot = "auto"; // [auto:For small boards, yes:Yes, no:No]
// Diameter of the hole. The thread is 6.35 mm, and printed holes get smaller
antenna_hole = 6.8; // 0.1
// Width of the connector's fixed hexagon, from flat side to flat side
antenna_hex = 8; // 0.1
// Room for the cable, between the circuit board and the wall
antenna_room = 18;

/* [Custom board, in mm] */
// Length of the circuit board, without the USB port and the antenna
custom_length = 50;
custom_width = 26;
custom_thickness = 1.6; // 0.1
// How far the USB port sticks out over the edge
custom_usb_out = 1.2; // 0.1
// Distance between two USB ports, or 0 if there is one in the middle
custom_usb_spacing = 0; // 0.1
// How far the antenna sticks out at the other end
custom_antenna_out = 0; // 0.1
// Width at that end that must stay free, for the antenna
custom_antenna_width = 18; // 0.1

/* [Fit, in mm] */
// Space around the circuit board on each side
board_gap = 0.25; // 0.05
// Space between the lid and the base. More makes the lid looser
lid_gap = 0.15; // 0.05
// How far the snaps stick out. More makes the lid hold tighter
snap = 0.4; // 0.05

/* [Output] */
part = "both"; // [both:Both parts ready to print, base:Base, lid:Lid, assembled:Closed case, board:Dummy board, clash:Test for overlaps]

/* [Hidden] */
$fn = 72;
e = 0.01;

// [length, width, thickness, USB out, USB spacing, antenna out, antenna width, has headers]
b = board == "c3_supermini" ? [22.5, 18.0, 1.2, 1.7, 0, 0, 9, false]
  : board == "xiao" ? [21.0, 17.8, 1.2, 1.5, 0, 0, 9, false]
  : board == "devkitc_v4" ? [48.2, 27.9, 1.6, 1.0, 0, 6.2, 18, true]
  : board == "devkit_v1" ? [51.5, 28.4, 1.6, 1.0, 0, 0, 18, true]
  : board == "s3_devkitc" ? [62.7, 25.4, 1.6, 1.0, 13.4, 6.2, 18, true]
  : [custom_length, custom_width, custom_thickness, custom_usb_out,
     custom_usb_spacing, custom_antenna_out, custom_antenna_width, true];

length = b[0];
width = b[1];
thickness = b[2];
usb_out = b[3];
usb_x = b[4] > 0 ? [-b[4] / 2, b[4] / 2] : [0];
antenna_out = b[5];
antenna_width = b[6] + 1.2;
with_headers = headers == "yes" || (headers == "auto" && b[7]);
external = antenna == "yes";
with_foot = external && (foot == "yes" || (foot == "auto" && length < 30));

wall = 2;
floor_t = 2;
roof = 2;
radius = 6;       // outer corners, seen from above
edge = 1.8;       // rounding of the top and bottom edge
tongue = 1.2;     // the rim of the lid that goes into the base
tongue_h = 3.2;
post = 1.4;       // walls that hold the board
lip = 0.7;        // how far the posts reach over the board
header_h = 11.5;  // 2.5 mm of plastic and the pins below it
usb = [9.6, 3.8]; // opening. A USB-C port is 9 x 3.2, and Micro-USB is smaller
plug = [12.8, 7]; // room for the plug of the cable

// Heights
board_z = floor_t + (with_headers ? header_h : 3);
top_z = board_z + thickness;        // upper side of the circuit board
split = top_z + 1.6;                // the case opens at the middle of the USB port
height = max(top_z + 5, external ? 13.2 : 0) + roof;

// The connector of an external antenna sits in the wall opposite the USB port,
// in the base, so that the lid comes off without it. In a low case the wall
// around it goes up into the lid.
antenna_z = 7.5;
collar = [11, 0.4];                 // a flat ring on the outside, for the washer and the nut
tab = 14;
with_tab = external && antenna_z + collar[0] / 2 > split - 0.5;
foot_out = 16;                      // how far the foot goes beyond the wall
foot_h = 1.8;

// The board's edge with the USB port is at y = 0. These are the walls.
side = width / 2 + board_gap + post + 0.2 + tongue + lid_gap;
front = -0.3;
back = length + max(board_gap + post + 0.2 + tongue + lid_gap,
                    antenna_out + tongue + lid_gap + 0.6,
                    external ? antenna_room : 0);
center_y = (front + back) / 2;

module outline(inset = 0) {
  translate([0, center_y])
    offset(r = radius - inset)
      square([2 * (side + wall - radius), back - front + 2 * (wall - radius)], center = true);
}

// The solid outer shape. The edges start at 45 degrees, so that they print
// without supports, and get steeper from there.
module shell() {
  steps = 8;
  k = edge / (1 - cos(45));
  hull() for (i = [0:steps]) {
    a = 45 * i / steps;
    inset = k * (1 - cos(a));
    z = k * (sin(45) - sin(a)) * 0.9;
    for (h = [z, height - z - e]) translate([0, 0, h]) linear_extrude(e) outline(inset);
  }
}

module below_split() {
  translate([-200, -200, -1]) cube([400, 400, split + 1]);
}

module cavity(top) {
  translate([0, 0, floor_t]) linear_extrude(top - floor_t) outline(wall);
}

// The openings for the USB ports, half in the base and half in the lid. The
// wall is thinner around them, so that the plug goes in all the way.
module usb_openings() {
  keep = max(0.8, usb_out + front);
  // Two ports share one recess
  hull() for (x = usb_x) translate([x, front - keep, split]) rotate([90, 0, 0]) {
    linear_extrude(e) rounded(plug, 2);
    translate([0, 0, wall]) linear_extrude(e) rounded(plug + [1, 1], 2.5);
  }
  for (x = usb_x) translate([x, front + e, split]) rotate([90, 0, 0])
    linear_extrude(wall * 2) rounded(usb, 1.4);
}

module rounded(size, r) {
  offset(r = r) square([size[0] - 2 * r, size[1] - 2 * r], center = true);
}

// The part of the wall that belongs to the base, although it is above the split
module antenna_tab(gap = 0) {
  if (with_tab) translate([-tab / 2 - gap, back - e, split - e])
    cube([tab + 2 * gap, 2 * wall, height - roof - split + (gap ? e : -lid_gap)]);
}

module antenna_wall() {
  // Two ribs hold the connector's hexagon, so that it doesn't turn with the nut
  top = with_tab ? height - roof - lid_gap : antenna_z + 5;
  for (s = [-1, 1]) scale([s, 1, 1]) translate([antenna_hex / 2 + 0.25, back - 2.4, floor_t - e])
    cube([2, 2.4 + e, top - floor_t + e]);
  translate([0, back + wall - 1, antenna_z]) rotate([-90, 0, 0]) cylinder(d = collar[0], h = 1 + collar[1]);
}

// A flat loop on the table. It is open in the middle, where the antenna turns.
module antenna_foot() {
  module shape(inset) {
    w = side + wall - edge;         // the case is this wide at the table
    difference() {
      translate([0, back - 5]) offset(r = radius - edge - inset) translate([-w + radius - edge, radius - edge])
        square([2 * (w - radius + edge), foot_out + wall + 5 - 2 * (radius - edge)]);
      translate([0, back + wall]) offset(r = 3 + inset) translate([-w + 8, -20])
        square([2 * w - 16, foot_out - 8 + 20]);
    }
  }
  difference() {
    for (i = [0 : 2]) linear_extrude(foot_h - 0.2 * i) shape([0.6, 0.25, 0][i]);
    // A hollow for antennas with a thick end
    translate([0, back + wall + e, antenna_z]) rotate([-90, 0, 0]) cylinder(d = 12.8, h = foot_out);
  }
}

// A ridge along both long sides that clicks into a groove
module snaps(out, half_length) {
  z = split - tongue_h + 1.1;
  for (s = [-1, 1]) translate([s * (side - lid_gap), center_y + 2, z]) rotate([90, 0, 0])
    linear_extrude(2 * half_length, center = true)
      polygon([[-s * 0.5, -out - 0.5], [s * out, 0], [-s * 0.5, out + 0.5]]);
}
snap_half = min(8, (back - front) / 5);

module base() {
  difference() {
    union() {
      intersection() { shell(); union() { below_split(); antenna_tab(); } }
      if (external) antenna_wall();
      if (with_foot) antenna_foot();
    }
    difference() {
      cavity(height);
      if (external) antenna_wall();
    }
    if (external) translate([0, back - 5, antenna_z]) rotate([-90, 0, 0]) cylinder(d = antenna_hole, h = 10);
    usb_openings();
    // Long pins swing toward this wall while the board goes in at an angle
    if (with_headers) translate([-width / 2, front - 0.8, floor_t])
      cube([width, 1, board_z - 1.5 - floor_t]);
    snaps(snap + 0.15, snap_half + 0.4);
    // A slot for a small screwdriver, to open the case
    if (external) translate([side + wall, back - 7, split]) cube([2.4, 6, 1.8], center = true);
    else translate([0, back + wall, split]) cube([9, 2.4, 1.8], center = true);
  }
  // Two ribs below the board, between the rows of pins
  rib = min(width - 8, 18);
  for (y = [length * 0.3, length * 0.8])
    translate([-rib / 2, y - 0.8, floor_t - e]) cube([rib, 1.6, board_z - floor_t + e]);
  // Guides beside the USB end, and corners with a lip that hold the other end
  intersection() {
    cavity(height);
    for (s = [-1, 1]) scale([s, 1, 1])
      translate([width / 2 + board_gap, front - e, floor_t - e]) cube([post, 5, top_z - floor_t + e]);
  }
  intersection() {
    translate([0, 0, floor_t - e]) linear_extrude(height) outline(wall + lid_gap + tongue + 0.2);
    for (s = [-1, 1]) scale([s, 1, 1]) difference() {
      translate([antenna_width / 2, length - 4, 0])
        cube([width / 2 + board_gap + post - antenna_width / 2, 4 + board_gap + post, top_z + 1.5]);
      // The board goes in at an angle, so it has some space below the lip
      translate([0, 0, -1]) cube([width / 2 + board_gap, length + board_gap, top_z + 1.35]);
      cube([width / 2 + board_gap, length - lip, height]);
    }
  }
}

// Radio waves. They let warm air out, and the dot is so thin that the
// board's light shows through it.
dot_y = length < 30 ? 9 : length * 0.3;
module waves() {
  room = back + wall - dot_y - 4.5;
  pitch = max(3.4, min(5, room / 5));
  for (r = [pitch * 1.6 : pitch : room]) {
    a = min(48, asin(min(1, (side - 4) / r)));
    for (i = [-a : 4 : a - 0.1]) hull() for (j = [i, min(a, i + 4)])
      translate([r * sin(j), dot_y + r * cos(j)]) circle(d = 1.5, $fn = 24);
  }
}

module lid() {
  difference() {
    union() {
      difference() {
        shell();
        below_split();
        cavity(height - roof);
      }
      // The rim. It leaves out the USB end, where the board touches the wall.
      // Above the split it grows out of the wall at 45 degrees.
      intersection() {
        difference() {
          union() {
            translate([0, 0, split - tongue_h]) linear_extrude(tongue_h + e) outline(wall + lid_gap);
            translate([0, 0, split]) linear_extrude(3) outline(wall - e);
          }
          translate([0, 0, split - tongue_h - 1]) linear_extrude(tongue_h + 2) outline(wall + lid_gap + tongue);
          hull() {
            translate([0, 0, split + 1]) linear_extrude(e) outline(wall + lid_gap + tongue);
            translate([0, 0, split + 1 + lid_gap + tongue]) linear_extrude(2) outline(wall);
          }
        }
        translate([-200, 6.2, 0]) cube([400, 400, height]);
      }
      intersection() {
        snaps(snap, snap_half);
        translate([0, 0, split - tongue_h]) linear_extrude(tongue_h) difference() {
          outline(wall - 1);
          outline(wall + lid_gap + tongue - 0.1);
        }
      }
    }
    usb_openings();
    antenna_tab(lid_gap);
    // The rim leaves out the connector
    if (with_tab) translate([-tab / 2 - lid_gap, back - 5, split - tongue_h - 1])
      cube([tab + 2 * lid_gap, 5, height - roof - split + tongue_h + 1]);
    translate([0, 0, height - roof - 1]) linear_extrude(roof + 2) waves();
    translate([0, dot_y, height - roof - 1]) cylinder(d = 5, h = roof + 1 - 0.6);
    // A ring marks the dot on the outside. A 0.4 mm nozzle needs grooves of about
    // 1 mm on the side that lies on the plate, or they close.
    translate([0, dot_y, height - 0.4]) difference() {
      cylinder(d = 7, h = 1);
      translate([0, 0, -1]) cylinder(d = 5, h = 3);
    }
  }
}

// The space that a board needs, to test the case against it
module dummy_board() {
  translate([-width / 2, 0, board_z]) cube([width, length, thickness]);
  for (x = usb_x) translate([x - 4.5, -usb_out, top_z]) cube([9, 7.5, 3.2]);
  translate([-width / 2 + 3, 8, top_z]) cube([width - 6, length - 12, 3.4]);
  // Antenna and its module
  translate([-b[6] / 2, length - 8, board_z + thickness]) cube([b[6], 8 + antenna_out, 3.4]);
  if (with_headers) for (s = [-1, 1])
    translate([s * (width / 2 - 1.27) - 1.27, board == "s3_devkitc" ? 6.7 : 0, board_z - 11])
      cube([2.54, length - (board == "s3_devkitc" ? 6.7 : 0), 11]);
  if (external) dummy_antenna();
}

// The largest usual sizes of an SMA or RP-SMA connector on a thin cable
module dummy_antenna() {
  outside = back + wall + collar[1];
  translate([0, 0, antenna_z]) rotate([-90, 0, 0]) {
    translate([0, 0, back - 2]) rotate(30) cylinder(d = 8 / cos(30), h = 2, $fn = 6);
    translate([0, 0, back - 7]) cylinder(d = 5, h = 5);        // the crimped end
    translate([0, 0, back - 14]) cylinder(d = 3, h = 7);       // the stiff start of the cable
    translate([0, 0, back]) cylinder(d = 6.35, h = 11.4);
    translate([0, 0, outside]) cylinder(d = 10.6, h = 0.6);    // washer
    translate([0, 0, outside + 0.6]) cylinder(d = 8 / cos(30), h = 2, $fn = 6);
    translate([0, 0, outside + 3]) cylinder(d = 12, h = 30); // the antenna's own end
  }
}

if (part == "base") base();
if (part == "lid") translate([0, 0, height]) rotate([0, 180, 0]) lid();
if (part == "assembled") { base(); lid(); }
if (part == "board") dummy_board();
if (part == "clash") {
  // Nothing may be left of this
  intersection() { dummy_board(); union() { base(); lid(); } }
  intersection() { base(); lid(); }
}
if (part == "both") {
  base();
  translate([2 * (side + wall) + 6, 0, height]) rotate([0, 180, 0]) lid();
}
