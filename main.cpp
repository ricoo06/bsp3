#include <iostream>
#include "room_allocator.hpp"

static const std::vector<bsp3::Request> sample_requests = {
  {1, 20, 3},
  {2, 20, 3},
  {3, 40, 10},
  {4, 30, 5},
};


static const std::vector<bsp3::Room> sample_rooms = {
  {1, 20},
  {2, 35},
  {3, 40},
  {4, 16},
};


#if 0
static const std::vector<std::set<bsp3::RoomId>> sample_connections = {
  /* empty */
  {2, 3},
};
#else
static const std::vector<std::set<bsp3::RoomId>> sample_connections = {};
#endif

static const int sample_days = 10;


static std::string
serialize_key (const bsp3::RoomKey &key)
{
  std::string s = "[ ";

  for (bsp3::RoomId id : key.room_ids)
    s += std::to_string(id) + " ";
  
  s += "]";
  return s;
}


int
main (int argc, char **argv)
{
  (void) argc;
  (void) argv;

  bsp3::RoomAllocator room_alloc(
    sample_requests, sample_rooms, sample_connections, sample_days);

  int rc = room_alloc.run();

  switch (rc) {
    case 0:
      std::cout << "SATISFIED" << std::endl;
      break;
    case +1:
      std::cout << "UNSATISFIED" << std::endl;
      break;
    default:
      std::cout << "UNKNOWN" << std::endl;
      break;
  }

  if (rc == 0) {
    auto decisions = room_alloc.decode();

    std::cout << "Decisions:" << std::endl;
    for (const bsp3::Decision &d : decisions)
      std::cout << std::format("Request {} in room {} on dates {} to {}",
        d.request_id, serialize_key(d.room_key), d.start_date, d.end_date)
      << std::endl;
  }

  room_alloc.show_stats();
  
  return 0;
}
