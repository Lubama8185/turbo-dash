#pragma once
// Shared timing zones for the profiler. Each zone counts only its own time
// (time spent in a zone nested inside it is counted for the inner zone).

namespace turbo::prof {
	enum Zone : int {
		Render,      // drawScene time not covered by any other zone (mostly real drawing)
		Present,     // swapBuffers: handing the frame to the driver
		Sched,       // scheduler time not covered below (actions, animations, other mods)
		Logic,       // GJBaseGameLayer::update time not covered below
		Physics,     // processCommands: player physics and collisions
		Moves,       // processMoveActionsStep itself (dispatch between trigger kinds)
		Area,        // processAreaActions: area triggers
		Dynamic,     // processDynamicObjectActions: follow/keyframe style triggers
		Particles,   // updateParticles
		Shader,      // updateShaderLayer: shader triggers
		Colors,      // updateLevelColors: color triggers
		Camera,      // updateCamera
		Vis,         // PlayLayer::updateVisibility
		Reset,       // PlayLayer::resetLevel time not covered below
		ResetVars,   // resetLevelVariables
		ResetAudio,  // resetAudio
		// Drill-down inside move triggers
		MoveTrig,    // processMoveActions
		RotateTrig,  // processRotationActions
		ScaleTrig,   // processTransformActions
		FollowTrig,  // processFollowActions
		AdvFollow,   // processAdvancedFollowActions
		PlayerFollow,// processPlayerFollowActions
		MoveObjs,    // moveObjects: actually moving the objects of a group
		ObjSection,  // updateObjectSection: re-filing a moved object into its level section
		// Drill-down inside visibility
		PreVis,      // preUpdateVisibility
		EnterFx,     // updateEnterEffects
		AreaFx,      // processAreaEffects
		ColorFx,     // GJEffectManager::processColors
		ApplyEnter,  // applyEnterEffect (per object)
		InvisBlock,  // updateInvisibleBlock (per object)
		// Particles (cocos2d particle systems)
		PartUpdate,  // CCParticleSystem::update: moving/aging every particle on the CPU
		PartDraw,    // CCParticleSystemQuad::draw: uploading and drawing particles
		// Between frames (outside drawScene) and audio
		Events,      // CCEGLView::pollEvents: window/input messages (between frames)
		PoolDrain,   // CCPoolManager::pop: freeing objects released this frame (between frames)
		Audio,       // FMOD loading: preload/load/stream sound and music files
		SpritePrep,  // fast-batch-draw: updating sprites before a batch is drawn
		Count
	};

	// Per-frame call counters (how many objects were touched).
	enum Counter : int {
		CntMoved,        // objects passed to moveObjects
		CntSection,      // updateObjectSection calls
		CntColor,        // GameObject::colorForMode calls
		CntOpacity,      // GameObject::groupOpacityMod calls
		CntEnter,        // applyEnterEffect calls
		CntSectionChange,// updateObjectSection calls where the object really changed section
		CntInvis,        // updateInvisibleBlock calls
		CntParallel,     // objects moved by the multi-core path
		CntParticles,    // particles alive, summed over all updated systems
		CntPartSystems,  // particle systems updated
		CntPartDraws,    // particle systems drawn
		CntPageFaults,   // Windows page faults during the frame (memory being mapped in)
		CntSprites,      // sprites prepared by fast-batch-draw
		CntCount
	};

	bool active();
	// For hooks that run between frames: add time to the frame that's ending.
	void addOutside(Zone z, double ms);
	void enter(Zone z);
	void leave();
	void count(Counter c, int n = 1);

	struct Scope {
		bool on;
		explicit Scope(Zone z) : on(active()) { if (on) enter(z); }
		~Scope() { if (on) leave(); }
		Scope(Scope const&) = delete;
		Scope& operator=(Scope const&) = delete;
	};
}
