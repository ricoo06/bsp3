# Ideas

## Constraint formulation
We have had several stages in the formulation of our final constraints.
At first we had a more complex set of formulae namely one formula stating that every booking shall be satisfied, one that every booking shall have exactly one room assigned to it, another one communicating that a booking shall only be satisfied by only one room and two further formulae encoding the idea that a booking shall be possible for the entirety of its length.
After some refinement we have come up with a different formulation.
First we contruct for each request a set that contains all possible placements that can fullfil it, taking into account the length of stay and the capacity of available rooms.
Then we encode that one and only one of these placements should be realized.
We then identify for every pair of requests whose placements intersect on a given room and we add that these two placements cannot be simultaneously fullfilled.

With that we've cut down the size of the necessary SAT encoding and drastically simplified the logic the solver has to deal with.

## Adding the possibility for connected rooms
After completing our encoding for a simplified version of the problem, namely request have a length of stay and a number of people, and rooms have a capacity, we upgraded our system to allow for rooms that are connected.
We did this by creating virtual rooms for every combination of the single rooms of a connected system of rooms.
This has added a substantial amount of clauses to the CNF encoding, mostly in the form of those encoding that at most one of the request fullfillments should be realized, but also a lot for the denial of overlapping bookings.
