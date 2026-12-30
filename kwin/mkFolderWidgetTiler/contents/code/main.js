console.log("mkFolderWidgetTiler: Initializing");

// Declare thse globally. They will be updated with the actual values by loadConfig().
var WINDOW_CLASS = "mkFolderWidget";
var MAX_WINDOWS = 4;
var COLUMN_WIDTH = 250;
var COLUMN_WIDTH_MIN = COLUMN_WIDTH;
var STAGGER_STEPS = 8;  // reset after this many steps
var STAGGER_OFFSET = 32; // offset per step
var staggerIndex = 0;

// Our dictionary: Key = desktop ID, Value = array of windows
var managedWindowsPerDesktop = {};

// Window that is currently being moved/resized with the mouse (null if there is none).
// The layout leaves it alone, only its slot is kept free.
var draggedWindow = null;

function loadConfig() {
	WINDOW_CLASS = readConfig("WindowClass", "mkFolderWidget").toString();
	MAX_WINDOWS = readConfig("MaxStack", 4);
	COLUMN_WIDTH = readConfig("ColumnWidth", 250);
	COLUMN_WIDTH_MIN = COLUMN_WIDTH;

	// Add logic here to recalculate existing windows if necessary
	console.log("mkFolderWidgetTiler: loadConfig() with MAX_WINDOWS=" + MAX_WINDOWS + " COLUMN_WIDTH=" + COLUMN_WIDTH + " WINDOW_CLASS=" + WINDOW_CLASS);
}

loadConfig();

function isWindowMatch(w) {
	if (!w || !w.resourceClass) return false;
	if (!w.caption || !w.caption.startsWith("/")) return false;
	if (w.resourceClass.toString().indexOf(WINDOW_CLASS) == -1) return false;
	if (w.minimized) return false;
	if (w.modal) return false;
	return true;
}

function layoutManagedWindows(desktopKey) {
	var managedWindows = managedWindowsPerDesktop[desktopKey] || [];

	if (managedWindows.length === 0) return;

	// The dragged window may be on its way to another screen, so prefer one that stays in place
	var reference = managedWindows[0];
	if (reference === draggedWindow && managedWindows.length > 1) {
		reference = managedWindows[1];
	}

	var area = workspace.clientArea(KWin.MaximizeArea, reference);
	var xPos = area.x + area.width - COLUMN_WIDTH;

	var count = managedWindows.length;
	var currentY = area.y;

	for (var j = 0; j < count; j++) {
		var windowBottom = area.y + Math.round(((j + 1) * area.height) / count);
		var windowHeight = windowBottom - currentY;

		if (managedWindows[j] !== draggedWindow) {
			managedWindows[j].frameGeometry = {
				x: xPos,
				y: currentY,
				width: COLUMN_WIDTH,
				height: windowHeight
			};
		}

		currentY += windowHeight;
	}
}


workspace.windowAdded.connect(function(w) {
	if (!isWindowMatch(w)) return;

	var dKey = getDesktopKey(w);

	// Cleanup
	if (!managedWindowsPerDesktop[dKey]) {
		managedWindowsPerDesktop[dKey] = [];
	}

	if (managedWindowsPerDesktop[dKey].length < MAX_WINDOWS) {
		var arr = managedWindowsPerDesktop[dKey];
		var targetIndex = -1;

		// Search backwards to find the NEWEST/LOWEST one if there are several identical windows
		for (var i = arr.length - 1; i >= 0; i--) {
			if (arr[i].caption === w.caption) {
				targetIndex = i;
				break;
			}
		}

		if (targetIndex !== -1) {
			// Inserts the new window directly below the found window
			arr.splice(targetIndex + 1, 0, w);
		} else {
			// If no window with the same path/title exists: append at the bottom as usual
			arr.push(w);
		}

		layoutManagedWindows(dKey);
	} else {
			var area = workspace.clientArea(KWin.MaximizeArea, w);
			var tilingLimitX = area.x + area.width - COLUMN_WIDTH;

			var newW = 640;
			var newH = 480;

			var baseX = tilingLimitX - newW;

			// Compute the cascade
			var step = staggerIndex % STAGGER_STEPS;
			var cycle = Math.floor(staggerIndex / STAGGER_STEPS);

			var offsetX = step * STAGGER_OFFSET;
			var offsetY = (step * STAGGER_OFFSET) + (cycle * STAGGER_OFFSET);

			var newX = baseX - offsetX;
			var newY = area.y + offsetY; // We start at the top of the workspace area


			// Safety check: don't push off the left edge of the screen
			if (newX < area.x) newX = area.x;
			// Safety check: don't push off the bottom edge of the screen
			if (newY + newH > area.y + area.height) newH = area.y + area.height - newY;

			w.frameGeometry = {
				x: newX,
				y: newY,
				width: newW,
				height: newH
			};

			// Increase the counter and reset it to 0 at STAGGER_STEPS
			staggerIndex = (staggerIndex + 1) % (STAGGER_STEPS * STAGGER_STEPS);
		}

	// ---------------------------------------
	// Additional signals for this window

	// Signal that gets triggered when this window is being moved to a different desktop
	w.desktopsChanged.connect(function() {
		handleDesktopChange(w);
	});

	// Signals that get triggered while this window is being dragged/resized
	var wasResized = false;
	w.interactiveMoveResizeStarted.connect(function() {
		draggedWindow = w;
	});

	w.interactiveMoveResizeStepped.connect(function(geometry) {
		draggedWindow = w;
		if (w.resize) {
			handleResizeStep(w, geometry);
		} else {
			handleMoveStep(w, geometry, false);
		}
		wasResized = w.resize;
	});

	// Signal that gets triggered when this window is being released after dragging/resize
	w.interactiveMoveResizeFinished.connect(function() {
		if (wasResized) {
			handleResizeFinished(w);
		} else {
			// Same rules as during the drag, so the result is what was shown
			handleMoveStep(w, w.frameGeometry, true);
		}
		wasResized = false;
		draggedWindow = null;

		// The dragged window takes its exact place now (position and column width)
		if (isAlreadyManaged(w)) {
			layoutManagedWindows(getDesktopKey(w));
		}
	});

/*
	// Previous method of group window raising: Use this in case reaction to stackingOrderChanged signal causes issues.
	// Signal that gets triggered when a window is activated
	w.activeChanged.connect(function() {
		if (w.active) {
			var currentDKey = getDesktopKey(w);
			var managedGroup = managedWindowsPerDesktop[currentDKey];

			if (managedGroup && isAlreadyManaged(w)) {
				// Raise all other windows of the managed group
				for (var i = 0; i < managedGroup.length; i++) {
					var otherW = managedGroup[i];
					if (otherW && otherW.internalId !== w.internalId) {
						workspace.raiseWindow(otherW);
					}
				}
			}
		}
	});
*/

	var isRaisingGroup = false; // prevent rekursion
	w.stackingOrderChanged.connect(function() {
		if (isRaisingGroup) return;

		var topWindow = null;
		var stack = workspace.stackingOrder;

		for (var i = stack.length - 1; i >= 0; i--) {
			var win = stack[i];
			if (win.normalWindow) {
				topWindow=win;
				break
			}
		}
		if (topWindow.internalId === w.internalId) {
			var managedGroup = managedWindowsPerDesktop[getDesktopKey(w)];
			if (managedGroup) {
				isRaisingGroup = true;
				for (var i = 0; i < managedGroup.length; i++) {
					var otherW = managedGroup[i];
					if (otherW && otherW.internalId !== w.internalId) {
						workspace.raiseWindow(otherW);
					}
				}
				workspace.raiseWindow(w);
				isRaisingGroup = false;
			}
		}
	});
});

// Window closed event. Remove from internal list and update remaining tiled windows's position.
workspace.windowRemoved.connect(function(w) {
	if (w === draggedWindow) draggedWindow = null;

	for (var dKey in managedWindowsPerDesktop) {
		var arr = managedWindowsPerDesktop[dKey];
		var index = arr.indexOf(w);

		if (index !== -1) {
			arr.splice(index, 1);
			layoutManagedWindows(dKey);
			return;
		}
	}
});

// Handle movement of windows between desktops
function handleDesktopChange(w) {
	// A free window that is dragged to another desktop stays free, it is only tiled when it reaches the screen edge
	if (w === draggedWindow && !isAlreadyManaged(w)) return;

	// Remove from previous desktop's tiling list and update positions
	for (var oldKey in managedWindowsPerDesktop) {
		var arr = managedWindowsPerDesktop[oldKey];
		var index = arr.indexOf(w);
		if (index !== -1) {
			arr.splice(index, 1);
			layoutManagedWindows(oldKey);
		}
	}

	// Insert into new desktop's tiling list (if there is space)
	if (isWindowMatch(w)) {
		var newKey = getDesktopKey(w);
		if (!managedWindowsPerDesktop[newKey]) {
			managedWindowsPerDesktop[newKey] = [];
		}

		if (managedWindowsPerDesktop[newKey].length < MAX_WINDOWS) {
			var arr = managedWindowsPerDesktop[newKey];
			var targetIndex = -1;

			for (var i = arr.length - 1; i >= 0; i--) {
				if (arr[i].caption === w.caption) {
					targetIndex = i;
					break;
				}
			}

			if (targetIndex !== -1) {
				arr.splice(targetIndex + 1, 0, w);
			} else {
				arr.push(w);
			}

			layoutManagedWindows(newKey);
		}
	}
}

// Helper: Remove window from being managed
function releaseWindow(w) {
	for (var dKey in managedWindowsPerDesktop) {
		var arr = managedWindowsPerDesktop[dKey];
		var index = arr.indexOf(w);

		if (index !== -1) {
			arr.splice(index, 1);
			layoutManagedWindows(dKey);
			return true;
		}
	}
	return false;
}

// Helper: Checks if window is already being handled by us
function isAlreadyManaged(w) {
	for (var dKey in managedWindowsPerDesktop) {
		if (managedWindowsPerDesktop[dKey].indexOf(w) !== -1) return true;
	}
	return false;
}

// Helper: Slot (0 = top) in a column with "count" windows for a window with this vertical position
function slotForY(y, height, area, count) {
	// Exception: If the window is at the top edge of the screen, assume it's supposed to go into the top slot
	if (y <= area.y) return 0;

	var slot = Math.floor((y + height / 2 - area.y) * count / area.height);
	return Math.max(0, Math.min(count - 1, slot));
}

// Helper: Is there another screen directly to the right of the window's screen?
function hasScreenToTheRight(w) {
	var own = w.output.geometry;
	return workspace.screens.some(function(screen) {
		var other = screen.geometry;
		return Math.abs(other.x - (own.x + own.width)) <= 1
			&& other.y < own.y + own.height && other.y + other.height > own.y;
	});
}

// Helper: Shall a free window that is being moved go into the column? Its right border has to touch the screen edge,
// beyond the edge counts too. If there is another screen behind the edge, the window may just be passing: then only
// a window that is released exactly at the edge counts.
function reachesColumn(w, geometry, area, released) {
	var distance = geometry.x + geometry.width - (area.x + area.width);
	if (hasScreenToTheRight(w)) {
		return released && Math.abs(distance) <= 4;
	}
	return distance >= -4;
}

// Window is being moved: insert it into the column, change its slot or release it. The other windows follow at once.
function handleMoveStep(w, geometry, released) {
	var area = workspace.clientArea(KWin.MaximizeArea, w);
	var dKey = getDesktopKey(w);

	if (isAlreadyManaged(w)) {
		// Released after it has been dragged away by one column width. It keeps its size.
		if (geometry.x + geometry.width <= area.x + area.width - COLUMN_WIDTH) {
			releaseWindow(w);
			return;
		}

		var arr = managedWindowsPerDesktop[dKey];
		var index = arr ? arr.indexOf(w) : -1;
		if (index === -1) return;

		var slot = slotForY(geometry.y, geometry.height, area, arr.length);
		if (slot !== index) {
			arr.splice(index, 1);
			arr.splice(slot, 0, w);
			layoutManagedWindows(dKey);
		}
	} else if (reachesColumn(w, geometry, area, released)) {
		if (!managedWindowsPerDesktop[dKey]) {
			managedWindowsPerDesktop[dKey] = [];
		}
		var column = managedWindowsPerDesktop[dKey];
		if (column.length >= MAX_WINDOWS) return;

		// Only the height is adjusted now, the width follows when the mouse button is released.
		// KWin keeps the grabbed spot of the window (relative to its size) below the cursor.
		var count = column.length + 1;
		var newHeight = Math.round(area.height / count);
		var grabbed = (workspace.cursorPos.y - geometry.y) / geometry.height;
		var newY = workspace.cursorPos.y - Math.max(0, Math.min(1, grabbed)) * newHeight;

		column.splice(slotForY(newY, newHeight, area, count), 0, w);
		w.frameGeometry = {
			x: geometry.x,
			y: newY,
			width: geometry.width,
			height: newHeight
		};
		layoutManagedWindows(dKey);
	}
}

// Window is being resized: if the left border of a managed window is dragged, the whole column follows
function handleResizeStep(w, geometry) {
	if (!isAlreadyManaged(w)) return;

	var area = workspace.clientArea(KWin.MaximizeArea, w);
	if (Math.abs(geometry.x + geometry.width - (area.x + area.width)) > 4) return;

	var newWidth = Math.max(COLUMN_WIDTH_MIN, geometry.width);
	if (newWidth !== COLUMN_WIDTH) {
		COLUMN_WIDTH = newWidth;
		layoutManagedWindows(getDesktopKey(w));
	}
}

function handleResizeFinished(w) {
	var area = workspace.clientArea(KWin.MaximizeArea, w);
	var dKey = getDesktopKey(w);
	var touchesEdge = Math.abs(w.x + w.width - (area.x + area.width)) <= 4;

	if (isAlreadyManaged(w)) {
		if (touchesEdge) {
			COLUMN_WIDTH = Math.max(COLUMN_WIDTH_MIN, w.width);
		} else {
			releaseWindow(w);
		}
	} else if (touchesEdge) {
		if (!managedWindowsPerDesktop[dKey]) {
			managedWindowsPerDesktop[dKey] = [];
		}
		var arr = managedWindowsPerDesktop[dKey];
		if (arr.length < MAX_WINDOWS) {
			arr.splice(slotForY(w.y, w.height, area, arr.length + 1), 0, w);
		}
	}
}

// Helper: Retrieve desktop name as string
function getDesktopKey(w) {
	if (w.onAllDesktops) return "all_desktops";

	// On Plasma 6, "w.desktops" is an array of desktop-objects
	if (w.desktops && w.desktops.length > 0) {
		return w.desktops[0].id.toString();
	}
	return "unknown_desktop";
}


// This signal is fired when you click "Apply" in the UI
options.configChanged.connect(function() {
	loadConfig();
});
