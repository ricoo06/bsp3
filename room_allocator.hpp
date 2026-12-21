#ifndef __bsp3_room_allocator_v3_hpp__
#define __bsp3_room_allocator_v3_hpp__

#include <algorithm>
#include <compare>
#include <string>
#include <vector>
#include <queue>
#include <set>
#include <map>
#include <unordered_map>
#include "cadical.hpp"


namespace bsp3 {

typedef int RequestId;
typedef int RoomId;
typedef int Date;


/*
 * Input
 */
struct Request {
  RequestId request_id;
  int num_people;
  int length_of_stay;
};


struct Room {
  RoomId room_id;
  int capacity;
};


/*
 * Output
 */
struct RoomKey {
  std::vector<RoomId> room_ids;

  std::strong_ordering
  operator<=> (const RoomKey &rhs)
  const
  {
    size_t min_size = std::min(room_ids.size(), rhs.room_ids.size());
      
    for (size_t i = 0; i < min_size; ++i) {
      if (room_ids.at(i) < rhs.room_ids.at(i))
        return std::strong_ordering::less;

      if (room_ids.at(i) > rhs.room_ids.at(i))
        return std::strong_ordering::greater;
    }
    
    int sign = static_cast<int>(room_ids.size()) - static_cast<int>(rhs.room_ids.size());

    if (sign < 0)
      return std::strong_ordering::less;

    if (sign > 0)
      return std::strong_ordering::greater;

    return std::strong_ordering::equivalent;
  }

  bool operator== (const RoomKey &rhs) const = default;


   bool
   intersects (const RoomKey &rhs)
   const
   {
     for (RoomId id_left : room_ids)
       for (RoomId id_right : rhs.room_ids)
         if (id_left == id_right)
           return true;

     return false;
   }
};

struct Decision {
  RequestId request_id;
  RoomKey room_key;
  Date start_date;
  Date end_date;
};


class RoomAllocator : public CaDiCaL::ExternalPropagator {
private:
  struct QrdTuple {
    RequestId request_id;
    RoomKey room_key;
    Date date;

    std::strong_ordering operator<=> (const QrdTuple &rhs) const = default;
  };

public:
  explicit
  RoomAllocator (const std::vector<Request> &requests,
                 const std::vector<Room> &rooms,
                 const std::vector<std::set<RoomId>> &connected_rooms,
                 int days);
  ~RoomAllocator ();
  int run ();
  std::vector<Decision> decode();
  void show_stats () const;

protected:
  void notify_assignment (const std::vector<int> &lits) override;
  void notify_new_decision_level () override;
  void notify_backtrack (size_t new_level) override;
  bool cb_check_found_model (const std::vector<int> &model) override;
  bool cb_has_external_clause (bool &is_forgettable);
  int cb_add_external_clause_lit () override;
  int cb_add_reason_clause_lit (int plit) override;
  int cb_propagate () override;
  int cb_decide () override;

private:
  void create_vars_ ();
  void create_start_var_ (const QrdTuple &qrd);
  void observe_vars_ ();
  void encode_ ();

  /*
   * Debug
   */
  std::string pr_ (const QrdTuple &qrd, int v = 0) const;
  std::string pr_ (const std::pair<RoomKey, Date> &rd) const;
  std::string pr_ (int v) const;
  void debug_show_ (const std::string &s) const;

private:
  /*
   * Input
   */
  std::unordered_map<RequestId, Request> requests_{};
  std::unordered_map<RoomId, Room> rooms_{};
  std::map<RoomKey, Room> rooms_keyed_{};
  int days_ = -1;

private:
  /*
   * Output
   */
  std::vector<Decision> decisions_;

private:
  /*
   * CaDiCaL bookkeeping
   */
  CaDiCaL::Solver slv_{};

  std::vector<int> trail_{};
  std::vector<size_t> level_lims_{};

  std::vector<std::vector<int>> pending_clauses_{};
  std::vector<int> ext_clause_{};
  size_t ext_idx_ = 0;
  
  int var_counter_ = 0;

  bool running_ = false;
  bool done_ = false;
  bool satisfied_ = false;

  // std::vector<std::vector<int>> top_clauses_{};

  /* ... */

private:
  /*
   * Domain-specific
   */
  std::map<QrdTuple, int> vars_start_enc_{};
  std::unordered_map<int, QrdTuple> vars_start_dec_{};
  
  std::unordered_map<RequestId, QrdTuple> requests_qrd_{};
  std::map<std::pair<RoomKey, Date>, std::vector<QrdTuple>> room_day_qrd_sets_{};

  struct PropData {
    std::queue<int> queued_lits{};
    // std::vector<size_t> level_idxs{};
    std::unordered_map<int, std::pair<int, int>> reasons{};

    std::vector<int> reason_clause{};
    size_t reason_idx = 0;
    bool reason_active = false;
  };

  PropData prop_{};
 
    struct {
    int num_start_vars = 0;
    int num_top_clauses = 0;
  } stats_{};
};


}

#endif /*__bsp3_room_allocator_v3_hpp__*/

