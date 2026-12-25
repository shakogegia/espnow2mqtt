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

/* [Look] */
// Name on the bottom. Leave it empty for none
label = "espnow2mqtt";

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
height = top_z + 5 + roof;

// The board's edge with the USB port is at y = 0. These are the walls.
side = width / 2 + board_gap + post + 0.2 + tongue + lid_gap;
front = -0.3;
back = length + max(board_gap + post + 0.2 + tongue + lid_gap,
                    antenna_out + tongue + lid_gap + 0.6);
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
    intersection() { shell(); below_split(); }
    cavity(split + 1);
    usb_openings();
    // Long pins swing toward this wall while the board goes in at an angle
    if (with_headers) translate([-width / 2, front - 0.8, floor_t])
      cube([width, 1, board_z - 1.5 - floor_t]);
    snaps(snap + 0.15, snap_half + 0.4);
    // A slot for a small screwdriver, to open the case
    translate([0, back + wall, split]) cube([9, 2.4, 1.8], center = true);
    if (label != "") translate([0, center_y, -e]) linear_extrude(0.4) rotate(90) mirror([1, 0])
      text(label, size = min(5, (back - front) / 12), halign = "center", valign = "center",
           font = "Liberation Sans:style=Bold", $fn = 16);
  }
  // Two ribs below the board, between the rows of pins
  rib = min(width - 8, 18);
  for (y = [length * 0.3, length * 0.8])
    translate([-rib / 2, y - 0.8, floor_t - e]) cube([rib, 1.6, board_z - floor_t + e]);
  // Guides beside the USB end, and corners with a lip that hold the other end
  intersection() {
    cavity(height);
    for (s = [-1, 1]) scale([s, 1, 1])
      translate([width / 2 + board_gap, 0.8, floor_t - e]) cube([post, 4, top_z - floor_t + e]);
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
    translate([0, 0, height - roof - 1]) linear_extrude(roof + 2) waves();
    translate([0, dot_y, height - roof - 1]) cylinder(d = 5, h = roof + 1 - 0.6);
    // A fine ring marks the dot on the outside
    translate([0, dot_y, height - 0.3]) difference() {
      cylinder(d = 6.2, h = 1);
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
