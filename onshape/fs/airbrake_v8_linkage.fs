FeatureScript 3095;
import(path : "onshape/std/geometry.fs", version : "3095.0");

// Cam kick-out airbrake, screwed assembly. V1 = inline housing, V2 = compact head inside the upper BT80 tube.
// All angles are physical, not a force simulation. Hardware: M3 self-tapping, M4 hinge screws.
function solid(id is Id) returns Query
{
    return qBodyType(qCreatedBy(id, EntityType.BODY), BodyType.SOLID);
}

function cylinderMM(context is Context, id is Id, radius is number, z0 is number, z1 is number) returns Query
{
    fCylinder(context, id, { "bottomCenter" : vector(0, 0, z0) * millimeter,
        "topCenter" : vector(0, 0, z1) * millimeter, "radius" : radius * millimeter });
    return solid(id);
}

function subtract(context is Context, id is Id, target is Query, tools is Query)
{
    try { opBoolean(context, id, { "targets" : target, "tools" : tools,
        "operationType" : BooleanOperationType.SUBTRACTION }); } catch { throw regenError("Subtraction failed at " ~ id); }
}

function tubeMM(context is Context, id is Id, ro is number, ri is number, z0 is number, z1 is number) returns Query
{
    var outer = cylinderMM(context, id + "outer", ro, z0, z1);
    var inner = cylinderMM(context, id + "inner", ri, z0 - 0.1, z1 + 0.1);
    subtract(context, id + "bore", outer, inner);
    return outer;
}

function polygonMM(context is Context, id is Id, points is array, z is number, height is number) returns Query
{
    var verts = [];
    for (var p in points)
        verts = append(verts, p * millimeter);
    verts = append(verts, verts[0]);
    var sketch = newSketchOnPlane(context, id + "sketch", {
        "sketchPlane" : plane(vector(0, 0, z) * millimeter, vector(0, 0, 1), vector(1, 0, 0)) });
    skPolyline(sketch, "outline", { "points" : verts });
    skSolve(sketch);
    opExtrude(context, id + "extrude", { "entities" : qSketchRegion(id + "sketch"),
        "direction" : vector(0, 0, 1), "endBound" : BoundingType.BLIND,
        "endDepth" : height * millimeter });
    opDeleteBodies(context, id + "deleteSketch", { "entities" : qCreatedBy(id + "sketch", EntityType.BODY) });
    return solid(id + "extrude");
}

function rotate2(p is Vector, angle is ValueWithUnits) returns Vector
{
    return vector(p[0] * cos(angle) - p[1] * sin(angle), p[0] * sin(angle) + p[1] * cos(angle));
}

function radialBox(context is Context, id is Id, r0 is number, r1 is number,
    y0 is number, y1 is number, z is number, h is number, angle is ValueWithUnits) returns Query
{
    var points = [];
    for (var p in [vector(r0, y0), vector(r1, y0), vector(r1, y1), vector(r0, y1)])
        points = append(points, rotate2(p, angle));
    return polygonMM(context, id, points, z, h);
}

function label(context is Context, q is Query, name is string, rgb is array)
{
    setProperty(context, { "entities" : q, "propertyType" : PropertyType.NAME, "value" : name });
    setProperty(context, { "entities" : q, "propertyType" : PropertyType.APPEARANCE,
        "value" : color(rgb[0], rgb[1], rgb[2]) });
}



function yc(context is Context,id is Id,r is number,y0 is number,y1 is number) returns Query {
 fCylinder(context,id,{"bottomCenter":vector(25,y0,0)*millimeter,"topCenter":vector(25,y1,0)*millimeter,"radius":r*millimeter});return solid(id);
}
function sector(context is Context,id is Id,ri is number,ro is number,half is number,z is number,h is number) returns Query {
 var pts=[];
 for(var k=0;k<=80;k+=1) {var t=(-half+2*half*k/80)*degree;pts=append(pts,vector(ro*cos(t),ro*sin(t)));}
 for(var k=80;k>=0;k-=1) {var t=(-half+2*half*k/80)*degree;pts=append(pts,vector(ri*cos(t),ri*sin(t)));}
 return polygonMM(context,id,pts,z,h);
}
function turn(context is Context,id is Id,b is Query,a is ValueWithUnits) {
 opTransform(context,id,{"bodies":b,"transform":rotationAround(line(vector(0,0,0)*millimeter,vector(0,0,1)),a)});
}

// ======================= V8: linkage airbrake (after the Lafayette Systems design), BT80 size =======================
// Servo inside the body, output up, turns a hub; 4 links push 4 flap levers; each flap hinges on a tangential axis at the
// TOP of its window and swings its lower edge out. Fully open (40 deg) = hub arm and link in line (over-centre).
// Mirrors tools/linkage_brake.py (offline model, collision-checked at 7 positions). z up = nose, mm.
const V8_ROUT = 32.2; const V8_RIN = 29.5; const V8_ZTOP = 66.0;
const V8_WHALF = 29.0; const V8_WZ0 = 11.0; const V8_WZ1 = 63.6;
const V8_HX = 28.6; const V8_HZ = 60.0;
const V8_FHALF = 27.5; const V8_FZ0 = 12.0; const V8_FT = 2.3;
const V8_LDX = -9.0; const V8_LDZ = -12.0; const V8_OPEN = 40.0;   // lever tip 12 mm below the hinge: long lever, easy on the servo
const V8_HUBR = 7.0; const V8_LT = 2.4; const V8_LAYER = 3.0;      // links 2 and 4 run 3 mm higher so neighbours pass over each other
const V8_BR = 3.0; const V8_BHALF = 5.5; const V8_EY0 = 5.8; const V8_EY1 = 9.5; const V8_PIN = 1.7;

function v8Tip(d is number) returns array {        // lever tip [R, z] at flap angle d (deg)
 var b = -d * degree;
 return [V8_HX + V8_LDX * cos(b) + V8_LDZ * sin(b), V8_HZ - V8_LDX * sin(b) + V8_LDZ * cos(b)];
}
function v8Gamma(ar is number, link is number) returns number {   // hub pin angle (deg) relative to the flap azimuth
 var c = (ar * ar + V8_HUBR * V8_HUBR - link * link) / (2 * ar * V8_HUBR);
 c = min(1, max(-1, c));
 return -(acos(c) / degree);
}
function v8Box(context is Context, id is Id, x0 is number, x1 is number, y0 is number, y1 is number, z0 is number, z1 is number) returns Query {
 return radialBox(context, id, x0, x1, y0, y1, z0, z1 - z0, 0 * degree);
}
function v8Cyl(context is Context, id is Id, r is number, z0 is number, z1 is number, x is number, y is number) returns Query {
 fCylinder(context, id, { "bottomCenter" : vector(x, y, z0) * millimeter, "topCenter" : vector(x, y, z1) * millimeter, "radius" : r * millimeter });
 return solid(id);
}
function v8YCyl(context is Context, id is Id, r is number, y0 is number, y1 is number, x is number, z is number) returns Query {
 fCylinder(context, id, { "bottomCenter" : vector(x, y0, z) * millimeter, "topCenter" : vector(x, y1, z) * millimeter, "radius" : r * millimeter });
 return solid(id);
}
function v8Union(context is Context, id is Id, qs is array) {
 try { opBoolean(context, id, { "tools" : qUnion(qs), "operationType" : BooleanOperationType.UNION }); } catch { throw regenError("Union failed at " ~ id); }
}
function v8Hinge(context is Context, id is Id, q is Query, ang is number) {       // rotate about the flap hinge axis (closed frame)
 opTransform(context, id, { "bodies" : q, "transform" : rotationAround(line(vector(V8_HX, 0, V8_HZ) * millimeter, vector(0, 1, 0)), ang * degree) });
}

function v8Flap(context is Context, id is Id) returns Query {
 var shell = sector(context, id + "shell", V8_ROUT - V8_FT, V8_ROUT, V8_FHALF, V8_FZ0, V8_HZ - 1.0 - V8_FZ0);
 var barrel = v8YCyl(context, id + "barrel", V8_BR, -V8_BHALF, V8_BHALF, V8_HX, V8_HZ);
 var web = v8Box(context, id + "web", V8_HX - 2.4, V8_ROUT - 0.3, -V8_BHALF, V8_BHALF, V8_HZ - 6, V8_HZ);
 var tx = V8_HX + V8_LDX; var tz = V8_HZ + V8_LDZ; var top = tz - V8_LT / 2 - 2.6;
 var foot = v8Box(context, id + "foot", tx - 2.6, V8_HX + 2.0, -3.0, 3.0, top - 3.2, top);
 var arm = v8Box(context, id + "arm", V8_HX - 0.8, V8_HX + 2.0, -3.0, 3.0, top - 3.2, V8_HZ);
 v8Union(context, id + "join", [shell, barrel, web, foot, arm]);
 // notches for the housing ears over the whole 0..60 deg swing
 for (var i = 0; i <= 8; i += 1) for (var s = 0; s < 2; s += 1) {
  var y0 = s == 0 ? V8_EY0 - 0.4 : -(V8_EY1 + 0.4); var y1 = s == 0 ? V8_EY1 + 0.4 : -(V8_EY0 - 0.4);
  var e = v8Box(context, id + ("ear" ~ i ~ "_" ~ s), V8_HX - 5.0, V8_RIN + 0.3, y0, y1, V8_HZ - 4.4, V8_HZ + 8);
  v8Hinge(context, id + ("earRot" ~ i ~ "_" ~ s), e, V8_OPEN * i / 8);
  subtract(context, id + ("earCut" ~ i ~ "_" ~ s), shell, e);
 }
 subtract(context, id + "pin", shell, v8YCyl(context, id + "pinTool", V8_PIN, -12, 12, V8_HX, V8_HZ));
 subtract(context, id + "stud", shell, v8Cyl(context, id + "studTool", 0.85, top - 3.5, top + 0.1, tx, 0));
 return shell;
}

function v8Housing(context is Context, id is Id, sdz is number) returns Query {
 var h = tubeMM(context, id + "wall", V8_ROUT, V8_RIN, 0, V8_ZTOP);
 for (var k = 0; k < 4; k += 1) {
  var w = sector(context, id + ("win" ~ k), V8_RIN - 1, V8_ROUT + 1, V8_WHALF, V8_WZ0, V8_WZ1 - V8_WZ0);
  turn(context, id + ("winT" ~ k), w, 90 * k * degree);
  subtract(context, id + ("winCut" ~ k), h, w);
 }
 var parts = [h];
 for (var k = 0; k < 4; k += 1) for (var s = 0; s < 2; s += 1) {
  var y0 = s == 0 ? V8_EY0 : -V8_EY1; var y1 = s == 0 ? V8_EY1 : -V8_EY0;
  var eb = v8Box(context, id + ("earBox" ~ k ~ s), V8_HX - 4.6, V8_RIN - 0.1, y0, y1, V8_HZ - 4.0, V8_ZTOP - 2);
  var ec = v8YCyl(context, id + ("earCyl" ~ k ~ s), 3.6, y0, y1, V8_HX, V8_HZ);
  subtract(context, id + ("earTrim" ~ k ~ s), ec, v8Box(context, id + ("earTrimTool" ~ k ~ s), V8_RIN - 0.1, 40, y0 - 1, y1 + 1, 50, 70));
  v8Union(context, id + ("earJoin" ~ k ~ s), [eb, ec]);
  turn(context, id + ("earT" ~ k ~ s), eb, 90 * k * degree);
  parts = append(parts, eb);
 }
 var x0s = [-29.6, 8.0]; var x1s = [-17.0, 29.6];
 for (var k = 0; k < 2; k += 1) {
  var l = v8Box(context, id + ("ledge" ~ k), x0s[k], x1s[k], -6, 6, 36.0 + sdz, 39.0 + sdz);
  turn(context, id + ("ledgeT" ~ k), l, 45 * degree);
  parts = append(parts, l);
 }
 parts = append(parts, tubeMM(context, id + "topRing", V8_ROUT, V8_RIN - 2.5, V8_WZ1, V8_ZTOP));
 parts = append(parts, tubeMM(context, id + "botRing", V8_ROUT, V8_RIN - 2.5, 0, 4));
 v8Union(context, id + "join", parts);
 for (var k = 0; k < 4; k += 1) {
  var p = v8YCyl(context, id + ("pin" ~ k), V8_PIN, -10.5, 10.5, V8_HX, V8_HZ);
  var n = v8Box(context, id + ("nut" ~ k), V8_HX - 3.2, V8_HX + 3.2, 7.4, 9.9, V8_HZ - 3.2, V8_HZ + 3.2);
  v8Union(context, id + ("pinNut" ~ k), [p, n]);
  turn(context, id + ("pinT" ~ k), p, 90 * k * degree);
  subtract(context, id + ("pinCut" ~ k), h, p);
  for (var j = 0; j < 2; j += 1) {
   var z = j == 0 ? V8_ZTOP - 1.75 : 2.0;
   fCylinder(context, id + ("rb" ~ k ~ j), { "bottomCenter" : vector(23.5, 0, z) * millimeter, "topCenter" : vector(33.5, 0, z) * millimeter, "radius" : V8_PIN * millimeter });
   turn(context, id + ("rbT" ~ k ~ j), solid(id + ("rb" ~ k ~ j)), (45 + 90 * k) * degree);
   subtract(context, id + ("rbCut" ~ k ~ j), h, solid(id + ("rb" ~ k ~ j)));
  }
 }
 var sx = [-18.8, 9.3];
 for (var k = 0; k < 2; k += 1) {
  var c = v8Cyl(context, id + ("sp" ~ k), 0.85, 35 + sdz, 39.5 + sdz, sx[k], 0);
  turn(context, id + ("spT" ~ k), c, 45 * degree);
  subtract(context, id + ("spCut" ~ k), h, c);
 }
 return h;
}

annotation { "Feature Type Name" : "V8 linkage airbrake" }
export const linkageBrakeV8 = defineFeature(function(context is Context, id is Id, definition is map)
 precondition {
  annotation { "Name" : "Flap opening (deg)", "Default" : 0 } isReal(definition.opening, { (unitless) : [0, 0, 40] } as RealBoundSpec);
  annotation { "Name" : "Show servo and BT80 tube references", "Default" : true } definition.refs is boolean;
 }
 {
 var d = definition.opening;
 var tipC = v8Tip(0); var tipO = v8Tip(V8_OPEN); var tip = v8Tip(d);
 var link = tipO[0] - V8_HUBR;
 var g0 = v8Gamma(tipC[0], link); var g = v8Gamma(tip[0], link);
 println("V8: flap " ~ d ~ " deg, hub/servo " ~ (g - g0) ~ " deg of " ~ (v8Gamma(tipO[0], link) - g0) ~ ", link " ~ link ~ " mm");
 var sdz = tipC[1] - 55.0;     // servo, ledges and hub socket follow the link plane (laid out for z 55)
 var hous = v8Housing(context, id + "housing", sdz);
 label(context, hous, "V8 housing - one piece, 4 flap windows, servo ledges, radial M3 bolts top and bottom", [.79, .83, .86]);
 for (var k = 0; k < 4; k += 1) {
  var f = v8Flap(context, id + ("flap" ~ k));
  v8Hinge(context, id + ("flapOpen" ~ k), f, -d);
  turn(context, id + ("flapT" ~ k), f, 90 * k * degree);
  label(context, f, "V8 flap F" ~ (k + 1) ~ " - hinged at the top (M3x20 + nut), lever with M2 ball stud", [.91, .69, .29]);
 }
 // hub
 var zt = tipC[1] - V8_LT / 2 - 1.3;
 var hub = v8Cyl(context, id + "hubDisc", V8_HUBR + 3.0, zt - 3.0, zt, 0, 0);
 var sock = tubeMM(context, id + "hubSock", 4.5, 2.5, 43.6 + sdz, zt - 2.9);
 v8Union(context, id + "hubJoin", [hub, sock]);
 subtract(context, id + "hubScrew", hub, v8Cyl(context, id + "hubScrewT", 1.2, zt - 4, zt + 1, 0, 0));
 for (var k = 0; k < 4; k += 1) {
  var a = (90 * k + g) * degree;
  subtract(context, id + ("hubPin" ~ k), hub, v8Cyl(context, id + ("hubPinT" ~ k), 0.85, zt - 3.5, zt + 1, V8_HUBR * cos(a), V8_HUBR * sin(a)));
 }
 label(context, hub, "V8 hub - on the SG90 spline (horn inside), 4 M2 link pins", [.18, .55, .34]);
 // links
 for (var k = 0; k < 4; k += 1) {
  var az = 90 * k * degree; var a = (90 * k + g) * degree;
  var lay = (k % 2) * V8_LAYER;
  var P = vector(V8_HUBR * cos(a), V8_HUBR * sin(a), tipC[1] + lay);
  var A = vector(tip[0] * cos(az), tip[0] * sin(az), tip[1] + lay);
  var v = A - P; var L = norm(v);
  var lid = id + ("link" ~ k);
  var bar = v8Box(context, lid + "bar", 0, L, -2.0, 2.0, -V8_LT / 2, V8_LT / 2);
  var e0 = v8Cyl(context, lid + "e0", 2.6, -V8_LT / 2, V8_LT / 2, 0, 0);
  var e1 = v8Cyl(context, lid + "e1", 2.6, -V8_LT / 2, V8_LT / 2, L, 0);
  v8Union(context, lid + "join", [bar, e0, e1]);
  subtract(context, lid + "h0", bar, v8Cyl(context, lid + "h0T", 1.1, -2, 2, 0, 0));
  subtract(context, lid + "h1", bar, v8Cyl(context, lid + "h1T", 1.3, -2, 2, L, 0));
  var yaw = atan2(v[1], v[0]); var pitch = atan2(v[2], sqrt(v[0] * v[0] + v[1] * v[1]));
  opTransform(context, lid + "pitch", { "bodies" : bar, "transform" : rotationAround(line(vector(0, 0, 0) * millimeter, vector(0, 1, 0)), -pitch) });
  opTransform(context, lid + "yaw", { "bodies" : bar, "transform" : rotationAround(line(vector(0, 0, 0) * millimeter, vector(0, 0, 1)), yaw) });
  opTransform(context, lid + "move", { "bodies" : bar, "transform" : transform(P * millimeter) });
  label(context, bar, "V8 link L" ~ (k + 1) ~ (k % 2 == 1 ? " (upper layer, 3 mm longer stud and hub bolt)" : " (lower layer)") ~ " - M2 bolt at the hub, M2 ball link at the flap", [.12, .47, .71]);
 }
 if (definition.refs) {
  var sb = v8Box(context, id + "servoBody", -16.0, 6.5, -6.1, 6.1, 16.5 + sdz, 39.0 + sdz);
  var st = v8Box(context, id + "servoTabs", -21.0, 11.5, -5.9, 5.9, 39.0 + sdz, 41.5 + sdz);
  var so = v8Cyl(context, id + "servoBoss", 5.9, 39.0 + sdz, 43.5 + sdz, 0, 0);
  var ss = v8Cyl(context, id + "servoSpline", 2.4, 43.5 + sdz, 47.3 + sdz, 0, 0);
  v8Union(context, id + "servoJoin", [sb, st, so, ss]);
  turn(context, id + "servoT", sb, 45 * degree);
  label(context, sb, "REF SG90 servo - output up, tabs on the two ledges (M2 screws)", [.23, .25, .28]);
  var t = tubeMM(context, id + "tube", 33.02, 32.51, -2, 70);
  for (var k = 0; k < 4; k += 1) {
   var w = sector(context, id + ("tw" ~ k), 32.0, 34.0, V8_WHALF, V8_WZ0, V8_WZ1 - V8_WZ0);
   turn(context, id + ("twT" ~ k), w, 90 * k * degree);
   subtract(context, id + ("twCut" ~ k), t, w);
  }
  label(context, t, "REF BT80 tube - 4 windows, 8 radial M3 holes (z 2 and z 64.25, at 45 deg + 90k)", [.86, .78, .55]);
 }
 });
