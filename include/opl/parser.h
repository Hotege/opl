/**
 * @file parser.h
 * @brief Parser interface for the opl language (not implemented yet).
 */

#ifndef _OPL_PARSER_H_
#define _OPL_PARSER_H_

#include "lexer.h"

namespace opl {
    /**
     * @brief Parser. Currently an empty placeholder class.
     *
     * Expected to be the stage after the lexer: it will consume the lexer's
     * tokens and parse the syntactic structure.
     */
    class OPL_EXPORT parser {
    };
}

#endif
