package com.monoflac.mc.audio;

import java.util.ArrayList;
import java.util.Collection;
import java.util.List;
import java.util.Random;

/**
 * Fisher-Yates shuffle queue with bounded playback history cursor and cycle-boundary
 * anti-repeat protection. Matches MonoFLAC C++'s {@code ShuffleQueue}.
 */
public final class ShuffleQueue {

    private static final int MAX_HISTORY = 4096;

    private final Random rng;
    private int trackCount = 0;
    private final List<Integer> bag = new ArrayList<>();
    private final List<Integer> history = new ArrayList<>();
    private int historyPos = -1;

    public ShuffleQueue() {
        this.rng = new Random();
    }

    public ShuffleQueue(long seed) {
        this.rng = new Random(seed);
    }

    public synchronized void setSeed(long seed) {
        rng.setSeed(seed);
    }

    public synchronized void reset(int trackCount) {
        reset(trackCount, -1);
    }

    public synchronized void reset(int trackCount, int currentIndex) {
        bag.clear();
        history.clear();
        historyPos = -1;
        this.trackCount = Math.max(0, trackCount);
        if (this.trackCount <= 0) {
            return;
        }

        refillBag(this.trackCount);
        if (currentIndex >= 0 && currentIndex < this.trackCount) {
            history.add(currentIndex);
            historyPos = 0;
            removeFromBag(currentIndex);
        }
    }

    public synchronized void setCurrent(int index, int trackCount) {
        if (trackCount <= 0) {
            invalidate();
            return;
        }
        if (trackCount != this.trackCount) {
            reset(trackCount, (index >= 0 && index < trackCount) ? index : -1);
            return;
        }
        if (index < 0 || index >= trackCount) {
            return;
        }
        if (index == currentIndex()) {
            return;
        }

        pushHistory(index);
        removeFromBag(index);
    }

    public synchronized int next(int trackCount) {
        return next(trackCount, null);
    }

    public synchronized int next(int trackCount, Collection<Integer> excludeIndices) {
        if (trackCount <= 0) {
            invalidate();
            return -1;
        }
        if (trackCount != this.trackCount) {
            int prevCur = currentIndex();
            if (prevCur < 0 || prevCur >= trackCount) {
                prevCur = -1;
            }
            reset(trackCount, prevCur);
        }

        boolean[] excluded = new boolean[trackCount];
        int excludedValidCount = 0;
        if (excludeIndices != null) {
            for (Integer ex : excludeIndices) {
                if (ex != null) {
                    int idx = ex;
                    if (idx >= 0 && idx < trackCount && !excluded[idx]) {
                        excluded[idx] = true;
                        excludedValidCount++;
                    }
                }
            }
        }
        int playableCount = trackCount - excludedValidCount;
        if (playableCount <= 0) {
            return -1;
        }

        // Advance through forward history if user previously stepped back with previous().
        if (historyPos + 1 < history.size()) {
            for (int p = historyPos + 1; p < history.size(); p++) {
                int candidate = history.get(p);
                if (candidate >= 0 && candidate < trackCount && !excluded[candidate]) {
                    historyPos = p;
                    return candidate;
                }
            }
        }

        // Pick first non-excluded unvisited track from current cycle.
        for (int i = 0; i < bag.size(); i++) {
            int candidate = bag.get(i);
            if (candidate >= 0 && candidate < trackCount && !excluded[candidate]) {
                bag.remove(i);
                pushHistory(candidate);
                return candidate;
            }
        }

        // Current cycle has no playable tracks left; start a fresh Fisher-Yates cycle.
        int avoid = currentIndex();
        refillBag(trackCount);

        int firstPlayable = -1;
        for (int i = 0; i < bag.size(); i++) {
            if (!excluded[bag.get(i)]) {
                firstPlayable = i;
                break;
            }
        }
        if (firstPlayable < 0) {
            return -1;
        }

        // Avoid repeating the immediately preceding track first when another playable track exists.
        if (avoid >= 0 && bag.get(firstPlayable) == avoid && playableCount > 1) {
            List<Integer> alternatives = new ArrayList<>(playableCount - 1);
            for (int i = firstPlayable + 1; i < bag.size(); i++) {
                if (!excluded[bag.get(i)]) {
                    alternatives.add(i);
                }
            }
            if (!alternatives.isEmpty()) {
                int swapIdx = alternatives.get(rng.nextInt(alternatives.size()));
                Integer tmp = bag.get(firstPlayable);
                bag.set(firstPlayable, bag.get(swapIdx));
                bag.set(swapIdx, tmp);
            }
        }

        int picked = bag.remove(firstPlayable);
        pushHistory(picked);
        return picked;
    }

    public synchronized int previous() {
        if (historyPos <= 0 || history.isEmpty()) {
            return -1;
        }
        historyPos--;
        return history.get(historyPos);
    }

    public synchronized void invalidate() {
        trackCount = 0;
        bag.clear();
        history.clear();
        historyPos = -1;
    }

    public synchronized int currentIndex() {
        if (historyPos >= 0 && historyPos < history.size()) {
            return history.get(historyPos);
        }
        return -1;
    }

    private void refillBag(int count) {
        bag.clear();
        for (int i = 0; i < count; i++) {
            bag.add(i);
        }
        for (int i = count - 1; i > 0; i--) {
            int j = rng.nextInt(i + 1);
            Integer tmp = bag.get(i);
            bag.set(i, bag.get(j));
            bag.set(j, tmp);
        }
    }

    private void removeFromBag(int index) {
        for (int i = 0; i < bag.size(); i++) {
            if (bag.get(i) == index) {
                bag.remove(i);
                return;
            }
        }
    }

    private void pushHistory(int index) {
        if (historyPos + 1 < history.size()) {
            history.subList(historyPos + 1, history.size()).clear();
        }
        history.add(index);
        if (history.size() > MAX_HISTORY) {
            int excess = history.size() - MAX_HISTORY;
            history.subList(0, excess).clear();
        }
        historyPos = history.size() - 1;
    }
}
