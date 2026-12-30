/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Abdelmalik Berrada

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

/*! \file lmssobolrsg.hpp
    \brief Sobol points with a left linear matrix scramble and a digital shift
*/

#ifndef quantlib_lms_sobol_rsg_hpp
#define quantlib_lms_sobol_rsg_hpp

#include <ql/methods/montecarlo/sample.hpp>
#include <cstdint>
#include <vector>

namespace QuantLib {

    //! Linearly scrambled Joe-Kuo D6 Sobol sequence.
    /*! A separate nonsingular lower triangular binary matrix and digital
        shift randomize each coordinate. The first point is the shift of
        the origin. Draw a power of two points, including the first one.

        For the tabulated Joe-Kuo D6 dimensions, the bit layout and
        integer seeding match the 30-bit LMS+shift construction in
        scipy.stats.qmc.Sobol (SciPy 1.17, integer seed).
        Coordinates lie in [0,1). Guard the zero endpoint before applying
        an unbounded inverse distribution.

        Reference: J. Matousek, "On the L2-discrepancy for anchored
        boxes", Journal of Complexity 14 (1998), 527-556.
    */
    class LmsSobolRsg {
      public:
        using sample_type = Sample<std::vector<Real>>;
        static constexpr unsigned int bits = 30;

        explicit LmsSobolRsg(Size dimensionality, std::uint32_t seed = 42);
        //! Deterministic scramble seeds from a single 32-bit parent seed.
        static std::vector<std::uint32_t> scrambleSeeds(std::uint32_t seed, Size count);
        const sample_type& nextSequence() const;
        const sample_type& lastSequence() const { return sequence_; }
        Size dimension() const { return point_.size(); }

      private:
        std::vector<std::vector<std::uint32_t>> directions_;
        mutable std::vector<std::uint32_t> point_;
        mutable sample_type sequence_;
        mutable std::uint32_t index_ = 0;
    };

}

#endif
