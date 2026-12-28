/**
 * @file custom_navtree.js
 * @brief Persist Doxygen navigation treeview open/collapsed state in localStorage.
 */
(function() {
    var STORAGE_KEY = "ze_navtree_state";
    var isRestoring = false;

    function loadState() {
        try {
            var raw = localStorage.getItem(STORAGE_KEY);
            return raw ? JSON.parse(raw) : {};
        } catch (e) {
            return {};
        }
    }

    function saveState(state) {
        try {
            localStorage.setItem(STORAGE_KEY, JSON.stringify(state));
        } catch (e) {
            /* Ignore storage quota or private-mode errors */
        }
    }

    function getNodeKey(li) {
        if (!li) {
            return null;
        }

        var parts = [];
        var cur = li;
        while (cur && cur.id !== "nav-tree") {
            if (cur.tagName === "LI") {
                var item = cur.querySelector(":scope > .item") || cur;
                var link = item.querySelector("a[href]:not([href^='javascript'])");
                if (link) {
                    var href = link.getAttribute("href");
                    if (href) {
                        if (parts.length === 0) {
                            return "href:" + href;
                        }
                        parts.unshift(href);
                        break;
                    }
                }
                var label = item.querySelector(".label") || item;
                var text = (label.textContent || "").replace(/\s+/g, " ").trim();
                if (text) {
                    parts.unshift(text);
                }
            }
            cur = cur.parentElement;
        }

        return parts.length > 0 ? "path:" + parts.join("/") : null;
    }

    function highlightCurrentLink() {
        var currentFile = window.location.pathname.split("/").pop();
        if (!currentFile) {
            return;
        }

        var links = document.querySelectorAll("#nav-tree a[href]");
        links.forEach(function(link) {
            var href = link.getAttribute("href");
            if (href && (href === currentFile || href.indexOf(currentFile) !== -1)) {
                var li = link.closest("li");
                if (li) {
                    li.classList.add("selected");
                }
            }
        });
    }

    function applySavedState() {
        var state = loadState();
        var arrows = document.querySelectorAll("#nav-tree .arrowhead");
        if (arrows.length === 0) {
            return;
        }

        isRestoring = true;
        try {
            arrows.forEach(function(arrow) {
                var li = arrow.closest("li");
                var key = getNodeKey(li);
                if (!key || !Object.prototype.hasOwnProperty.call(state, key)) {
                    return;
                }

                var wantOpen = state[key] === "open";
                var isClosed = arrow.classList.contains("closed");
                var isOpen = arrow.classList.contains("opened");
                var toggle = arrow.closest("a");
                if (!toggle) {
                    return;
                }

                if (wantOpen && isClosed) {
                    toggle.click();
                } else if (!wantOpen && isOpen) {
                    toggle.click();
                }
            });
        } finally {
            isRestoring = false;
        }

        highlightCurrentLink();
    }

    function attachListeners() {
        var navTree = document.getElementById("nav-tree");
        if (!navTree) {
            return false;
        }
        if (navTree.dataset.zeNavBound === "1") {
            return true;
        }
        navTree.dataset.zeNavBound = "1";

        navTree.addEventListener("click", function(event) {
            if (isRestoring) {
                return;
            }
            var toggle = event.target.closest("a");
            if (!toggle) {
                return;
            }
            var arrow = toggle.querySelector(".arrowhead");
            if (!arrow) {
                return;
            }
            var li = toggle.closest("li");
            var key = getNodeKey(li);
            if (!key) {
                return;
            }

            setTimeout(function() {
                var state = loadState();
                if (arrow.classList.contains("opened")) {
                    state[key] = "open";
                } else if (arrow.classList.contains("closed")) {
                    state[key] = "closed";
                }
                saveState(state);
            }, 0);
        });

        var observer = new MutationObserver(function() {
            applySavedState();
        });
        observer.observe(navTree, {childList: true, subtree: true});
        return true;
    }

    function init() {
        attachListeners();
        applySavedState();
        [100, 300, 600, 1000].forEach(function(delay) {
            setTimeout(function() {
                attachListeners();
                applySavedState();
            }, delay);
        });
    }

    if (document.readyState === "loading") {
        document.addEventListener("DOMContentLoaded", init);
    } else {
        init();
    }
})();
