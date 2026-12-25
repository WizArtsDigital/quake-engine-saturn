// Test script for the headless engine build.
// Proves three things: the script interpreter runs, entities spawn from the
// map, and physics collides with the level geometry.

float frame_count;

void() main = {};

void() StartFrame =
{
	frame_count = frame_count + 1;
	if (frame_count == 24 || frame_count == 48 || frame_count == 72 || frame_count == 96 || frame_count == 120)
	{
		dprint ("heartbeat: frame ");
		dprint (ftos (frame_count));
		dprint (", game time ");
		dprint (ftos (time));
		dprint ("\n");
	}
};

void() PlayerPreThink = {};
void() PlayerPostThink = {};
void() ClientKill = {};
void() ClientConnect = {};
void() PutClientInServer = {};
void() ClientDisconnect = {};
void() SetNewParms = {};
void() SetChangeParms = {};

void() worldspawn =
{
	dprint ("worldspawn: test room loaded\n");
};

void() info_player_start = {};

void() light =
{
	remove (self);
};

void() crate_touch =
{
	if (self.landed)
		return;
	self.landed = TRUE;
	dprint ("crate landed at ");
	dprint (vtos (self.origin));
	dprint (", game time ");
	dprint (ftos (time));
	dprint ("\n");
};

void() test_crate =
{
	self.solid = SOLID_BBOX;
	self.movetype = MOVETYPE_TOSS;
	setsize (self, '-16 -16 -16', '16 16 16');
	self.touch = crate_touch;
	dprint ("crate spawned at ");
	dprint (vtos (self.origin));
	dprint ("\n");
};

// Two balls thrown across the room. They bounce off the walls, the floor and
// the ramp, which gives the collision code traces at every angle.
//   spawnflags 0: a single point, collides against the exact level geometry
//   spawnflags 1: a small box, collides as the person-sized shape
void() ball_touch =
{
	self.touches = self.touches + 1;
	if (self.touches > 5)
		return;
	dprint ("ball ");
	dprint (ftos (self.ball_id));
	dprint (" bounce ");
	dprint (ftos (self.touches));
	dprint (" at ");
	dprint (vtos (self.origin));
	dprint ("\n");
};

void() test_ball =
{
	self.solid = SOLID_BBOX;
	self.movetype = MOVETYPE_BOUNCE;
	self.touch = ball_touch;
	if (self.spawnflags)
	{
		self.ball_id = 2;
		setsize (self, '-4 -4 -4', '4 4 4');
		self.velocity = '-150 200 100';
	}
	else
	{
		self.ball_id = 1;
		setsize (self, '0 0 0', '0 0 0');
		self.velocity = '220 130 250';
	}
};

// Three sliders. They move the way monsters do while airborne: they fall, and
// when they meet a surface they slide along it instead of bouncing.
//   spawnflags 0: flies into the east wall above the ramp, slides down it
//   spawnflags 1: flies into a corner, where two walls meet
//   spawnflags 2: drops onto the slope of the ramp
void() slider_touch =
{
	self.touches = self.touches + 1;
	if (self.touches > 4)
		return;
	dprint ("slider ");
	dprint (ftos (self.ball_id));
	dprint (" contact ");
	dprint (ftos (self.touches));
	dprint (" at ");
	dprint (vtos (self.origin));
	dprint ("\n");
};

void() test_slider =
{
	self.solid = SOLID_BBOX;
	self.movetype = MOVETYPE_STEP;
	self.touch = slider_touch;
	setsize (self, '-8 -8 -8', '8 8 8');
	if (self.spawnflags == 2)
	{
		self.ball_id = 5;
		self.velocity = '150 0 0';
	}
	else if (self.spawnflags == 1)
	{
		self.ball_id = 4;
		self.velocity = '300 200 120';
	}
	else
	{
		self.ball_id = 3;
		self.velocity = '400 80 150';
	}
};
